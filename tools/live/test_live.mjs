// Checks live play on the PC end to end: tools/live/serve.py on its own port
// with its own copy of the page, headless Chromium on it, console lines sent
// with send.py, a snapshot laid back by dw_restore, and a new build on disk
// that reloads the page with its run.
//
//   node tools/live/test_live.mjs
//
// Every step prints PASS or FAIL; the last line is the verdict, and the exit
// code is 1 on any failure. Everything it makes is under dev/live-test/
// (gitignored). It never touches dev/live-port.txt or web/dist, so a play-live
// window open beside it keeps playing.
import { spawn, spawnSync } from 'node:child_process';
import { copyFileSync, existsSync, mkdirSync, readFileSync, rmSync, utimesSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { findBrowser, NO_BROWSER, tempEnv } from '../local.mjs';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..');
const LIVE = join(ROOT, 'tools', 'live');
const DIR = join(ROOT, 'dev', 'live-test');
const BUILD = join(ROOT, 'web', 'dist', 'index.html');
const PAGE = join(DIR, 'index.html');
const PORT_FILE = join(DIR, 'port.txt');
const PROFILE = join(DIR, 'chrome-profile');
// DW_CHROME and DW_CACHE (the environment or local.env), see tools/local.mjs.
const CHROME = findBrowser();
if (!CHROME) { console.log(NO_BROWSER); console.log('VERDICT FAIL'); process.exit(1); }
const ENV = tempEnv({ PYTHONDONTWRITEBYTECODE: '1' });
const TEST_PORT = 8891;                 // play-live uses 8791

let failures = 0;
const check = (ok, what) => { console.log(`${ok ? 'PASS' : 'FAIL'} ${what}`); if (!ok) ++failures; };
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

if (!existsSync(BUILD)) { console.log('FAIL no build: run python web/build.py'); console.log('VERDICT FAIL'); process.exit(1); }
mkdirSync(DIR, { recursive: true });
rmSync(PROFILE, { recursive: true, force: true });
copyFileSync(BUILD, PAGE);

// ---- the server ------------------------------------------------------------------
const server = spawn('python', ['-B', join(LIVE, 'serve.py'), '--port', String(TEST_PORT),
  '--page', PAGE, '--port-file', PORT_FILE], { env: ENV, stdio: ['ignore', 'pipe', 'pipe'] });
let serverOut = '';
server.stdout.on('data', (d) => { serverOut += d; });
server.stderr.on('data', (d) => { serverOut += d; });

let chrome = null, ws = null, nextId = 1;
const pending = new Map();
const consoleLines = [];
function cdp(method, params = {}) {
  const id = nextId++;
  ws.send(JSON.stringify({ id, method, params }));
  return new Promise((res, rej) => pending.set(id, { res, rej }));
}
async function evaluate(expr) {
  const r = await cdp('Runtime.evaluate', { expression: expr, returnByValue: true, awaitPromise: true });
  if (r.exceptionDetails) throw new Error(r.exceptionDetails.text + ' ' + (r.exceptionDetails.exception?.description || ''));
  return r.result.value;
}
const KEYS = { Enter: { key: 'Enter', code: 'Enter', windowsVirtualKeyCode: 13 } };
async function press(k, ms = 60) {
  await cdp('Input.dispatchKeyEvent', { type: 'keyDown', ...KEYS[k] });
  await sleep(ms);
  await cdp('Input.dispatchKeyEvent', { type: 'keyUp', ...KEYS[k] });
}
async function waitFor(fn, ms, step = 100) {
  const end = Date.now() + ms;
  for (;;) {
    let v = null;
    try { v = await fn(); } catch { v = null; }      // a reloading page throws
    if (v) return v;
    if (Date.now() > end) return null;
    await sleep(step);
  }
}

// The run as the page hands it to the server, parsed.
const SNAP = `(typeof ready !== 'undefined' && ready && Module._dw_snapshot)
  ? Module.UTF8ToString(Module._dw_snapshot()) : ''`;
function parse(text) {
  if (!text || !text.startsWith('DWLIVE1\n')) return null;
  const out = { text };
  for (const line of text.split('\n')) {
    let m;
    if ((m = /^seed=(\d+)$/.exec(line))) out.seed = Number(m[1]);
    else if ((m = /^(state|world)=(\d+):(.*)$/.exec(line))) {
      out[m[1] + 'N'] = Number(m[2]);
      out[m[1]] = Buffer.from(m[3], 'base64');
    }
  }
  return out;
}
const snapshot = async () => parse(await evaluate(SNAP));
function restoreExpr(text) {
  return `(() => { const p = Module.stringToNewUTF8(${JSON.stringify(text)});
    try { return Module._dw_restore(p); } finally { Module._free(p); } })()`;
}
function sendLines(port, ...lines) {
  const r = spawnSync('python', ['-B', join(LIVE, 'send.py'), '--port', String(port), ...lines],
    { env: ENV, encoding: 'utf8', timeout: 30000 });
  return { code: r.status, out: (r.stdout || '') + (r.stderr || '') };
}

// The points are a 32-bit count in the state: this value's bytes are the mark.
const POINTS = 987654;
const pointsMark = Buffer.alloc(4); pointsMark.writeUInt32LE(POINTS);
// One block at the top of the world, in the far corner from where the player
// stands (tp 30 30): column 88,88 of g_solid, the first part after the 8-byte
// header (world.cpp liveParts), bit 31 is z 31.
const FLIP_AT = 8 + (88 * 96 + 88) * 4 + 3, FLIP_BIT = 0x80;

async function main() {
  const url = await waitFor(() => (/LIVE (http:\/\/127\.0\.0\.1:(\d+)\/)/.exec(serverOut) || [])[1], 10000);
  check(!!url, `the server starts on its own port (${url || serverOut.trim() || 'no output'})`);
  if (!url) return;
  const port = Number(/:(\d+)\/$/.exec(url)[1]);
  check(readFileSync(PORT_FILE, 'utf8').trim() === String(port), 'its port is in its own file, not dev/live-port.txt');
  check(await (await fetch(url + 'version')).text() !== '', 'the server reports a build version');

  chrome = spawn(CHROME, ['--headless=new', '--mute-audio', '--remote-debugging-port=0',
    `--user-data-dir=${PROFILE}`, '--no-first-run', '--no-default-browser-check', '--disable-gpu',
    '--autoplay-policy=no-user-gesture-required', url], { stdio: 'ignore', env: ENV });
  const devPort = await waitFor(() => {
    try { return parseInt(readFileSync(join(PROFILE, 'DevToolsActivePort'), 'utf8').split('\n')[0], 10) || 0; }
    catch { return 0; }
  }, 10000);
  const target = devPort && await waitFor(async () => {
    const list = await (await fetch(`http://127.0.0.1:${devPort}/json/list`)).json();
    return list.find((t) => t.type === 'page' && t.url.startsWith(url));
  }, 10000);
  if (!target) throw new Error('no browser page on the live server');
  ws = new WebSocket(target.webSocketDebuggerUrl);
  await new Promise((r) => ws.addEventListener('open', r, { once: true }));
  ws.addEventListener('message', (ev) => {
    const m = JSON.parse(ev.data);
    if (m.id && pending.has(m.id)) {
      const p = pending.get(m.id); pending.delete(m.id);
      m.error ? p.rej(new Error(m.error.message)) : p.res(m.result);
    } else if (m.method === 'Runtime.consoleAPICalled') {
      consoleLines.push(`${m.params.type}: ${m.params.args.map((a) => a.value ?? a.description).join(' ')}`);
    } else if (m.method === 'Runtime.exceptionThrown') {
      consoleLines.push(`exception: ${m.params.exceptionDetails.exception?.description || m.params.exceptionDetails.text}`);
    }
  });
  await cdp('Runtime.enable');
  await cdp('Emulation.setDeviceMetricsOverride', { width: 1256, height: 844, deviceScaleFactor: 1, mobile: false });

  // ---- a run, and console lines from outside the page --------------------------
  check(!!await waitFor(() => evaluate(`typeof ready !== 'undefined' && ready === true`), 15000), 'the served page loads and the game starts');
  check(!!await waitFor(() => evaluate(`!!document.querySelector('script[src="/live.js"]')`), 2000), 'the server adds live.js to the page');
  check(await evaluate(SNAP) === '', 'no snapshot while no run is going');
  await sleep(1500);                                   // past the boot splash
  await press('Enter');
  const a = await waitFor(snapshot, 15000);
  check(!!a, 'ENTER starts a run and the snapshot follows it');
  if (!a) return;
  check(a.state?.length === a.stateN && a.world?.length === a.worldN,
    `the snapshot holds the whole state and world (${a.stateN} and ${a.worldN} bytes)`);
  check(a.world?.subarray(0, 4).toString('latin1') === 'DLW2', 'the world part starts with its mark');
  check(!a.state.includes(pointsMark), 'a new run has none of the test points');

  const s1 = sendLines(port, 'seed', `points ${POINTS}`, 'tp 30 30');
  check(s1.code === 0 && s1.out.includes('SEND PASS'), 'send.py runs three lines on the page');
  check(s1.out.includes(`Seed ${a.seed}.`), `the seed line answers with the run's seed (${a.seed})`);
  check(s1.out.includes(`Points ${POINTS}.`), 'the points line answers with its reply');
  const s2 = sendLines(port, 'nosuchcmd');
  check(s2.code === 1 && s2.out.includes('FAIL') && s2.out.includes('SEND FAIL'), 'an unknown line comes back FAIL, exit 1');

  const b = await snapshot();
  check(!!b && b.state.includes(pointsMark), 'the points reach the snapshot');
  if (!b) return;

  // ---- dw_restore lays a snapshot back --------------------------------------
  const flipped = Buffer.from(b.world);
  flipped[FLIP_AT] ^= FLIP_BIT;
  const want = flipped[FLIP_AT];
  const edited = b.text.replace(/^world=(\d+):.*$/m, `world=$1:${flipped.toString('base64')}`);
  check(await evaluate(restoreExpr(edited)) === 1, 'dw_restore takes the snapshot');
  check(await evaluate(restoreExpr('not a snapshot')) === 0, 'dw_restore refuses text that is not one');
  const c = await waitFor(async () => {
    const s = await snapshot();
    return s && s.world[FLIP_AT] === want ? s : null;
  }, 15000);
  check(!!c, 'after loading, the world is the one handed in (one block changed)');
  if (!c) return;
  check(c.seed === b.seed, 'the same seed');
  check(c.state.includes(pointsMark), 'the player state comes back (the points)');

  // ---- a new build reloads the page, carrying the run -------------------------
  await evaluate('window.__liveMark = 1');
  const now = new Date();
  utimesSync(PAGE, now, now);
  const reloaded = await waitFor(async () => (await evaluate('typeof window.__liveMark')) === 'undefined', 15000, 250);
  check(!!reloaded, 'a new build on disk reloads the page');
  const d = await waitFor(async () => {
    const s = await snapshot();
    return s && s.world[FLIP_AT] === want && s.state.includes(pointsMark) ? s : null;
  }, 20000, 200);
  check(!!d, 'the reloaded page plays on with the same world and player');
  check(!!d && d.seed === b.seed, 'and the same seed');
  const s3 = sendLines(port, 'seed');
  check(s3.code === 0 && s3.out.includes(`Seed ${b.seed}.`), 'console lines reach the reloaded page');

  const errors = consoleLines.filter((l) => /^(error|exception)/.test(l));
  check(errors.length === 0, `no errors in the page console${errors.length ? ': ' + errors.join(' | ') : ''}`);
}

try {
  await main();
} catch (e) {
  check(false, 'test ran to the end: ' + e.message);
} finally {
  try { ws?.close(); } catch {}
  if (chrome) {
    const gone = new Promise((r) => { if (chrome.exitCode !== null) r(); else chrome.once('exit', r); });
    chrome.kill();
    await Promise.race([gone, sleep(5000)]);
  }
  const srvGone = new Promise((r) => { if (server.exitCode !== null) r(); else server.once('exit', r); });
  server.kill();
  await Promise.race([srvGone, sleep(5000)]);
  try { rmSync(PROFILE, { recursive: true, force: true, maxRetries: 10, retryDelay: 200 }); }
  catch (e) { console.log(`note: the test profile stays in dev/live-test (${e.code})`); }
}
console.log(`VERDICT ${failures ? 'FAIL' : 'PASS'} (${failures} failed)`);
process.exit(failures ? 1 : 0);
