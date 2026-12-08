// Presses Shift in the real web build (dev/web-test/index.html), in headless
// Chromium: one press turns running on, the next turns it off, and holding
// the key does not flip it again. PASS or FAIL per step, verdict last.
//
//   node tools/press_run_toggle.mjs
import { spawn } from 'node:child_process';
import { mkdirSync, rmSync, writeFileSync, existsSync, readFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { findBrowser, NO_BROWSER } from './local.mjs';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const PAGE = join(ROOT, 'dev', 'web-test', 'index.html');
const SHOTS = join(ROOT, 'dev', 'shots', 'u-web');
const PROFILE = join(ROOT, 'dev', 'chrome-run-profile');
const CHROME = findBrowser();
if (!CHROME) { console.log(NO_BROWSER); console.log('VERDICT FAIL'); process.exit(1); }
const PORT_FILE = join(PROFILE, 'DevToolsActivePort');
const SCR = { TITLE: 0, PLAY: 1, PAUSE: 2, CONTROLS: 5 };

let failures = 0;
const check = (ok, what) => { console.log(`${ok ? 'PASS' : 'FAIL'} ${what}`); if (!ok) ++failures; };
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

if (!existsSync(PAGE)) { console.log('FAIL no build: run python -B web/build.py'); console.log('VERDICT FAIL'); process.exit(1); }
mkdirSync(SHOTS, { recursive: true });
rmSync(PROFILE, { recursive: true, force: true });

const chrome = spawn(CHROME, [
  '--headless=new', '--mute-audio', '--remote-debugging-port=0',
  `--user-data-dir=${PROFILE}`, '--no-first-run', '--no-default-browser-check',
  '--disable-gpu', '--autoplay-policy=no-user-gesture-required', 'about:blank',
], { stdio: 'ignore' });

let ws, nextId = 1;
const pending = new Map();
const consoleLines = [];
function send(method, params = {}) {
  const id = nextId++;
  ws.send(JSON.stringify({ id, method, params }));
  return new Promise((res, rej) => pending.set(id, { res, rej }));
}
async function evaluate(expr) {
  const r = await send('Runtime.evaluate', { expression: expr, returnByValue: true, awaitPromise: true });
  if (r.exceptionDetails) throw new Error(r.exceptionDetails.text + ' ' + (r.exceptionDetails.exception?.description || ''));
  return r.result.value;
}
async function shot(name) {
  const r = await send('Page.captureScreenshot', { format: 'png' });
  writeFileSync(join(SHOTS, name + '.png'), Buffer.from(r.data, 'base64'));
}
const KEYS = {
  Enter: { key: 'Enter', code: 'Enter', windowsVirtualKeyCode: 13 },
  ArrowUp: { key: 'ArrowUp', code: 'ArrowUp', windowsVirtualKeyCode: 38 },
  ArrowLeft: { key: 'ArrowLeft', code: 'ArrowLeft', windowsVirtualKeyCode: 37 },
  ArrowRight: { key: 'ArrowRight', code: 'ArrowRight', windowsVirtualKeyCode: 39 },
  ArrowDown: { key: 'ArrowDown', code: 'ArrowDown', windowsVirtualKeyCode: 40 },
  Escape: { key: 'Escape', code: 'Escape', windowsVirtualKeyCode: 27 },
  KeyT: { key: 't', code: 'KeyT', windowsVirtualKeyCode: 84 },
  Shift: { key: 'Shift', code: 'ShiftLeft', windowsVirtualKeyCode: 16 },
};
const keyDown = (k) => send('Input.dispatchKeyEvent', { type: 'keyDown', ...KEYS[k] });
const keyUp = (k) => send('Input.dispatchKeyEvent', { type: 'keyUp', ...KEYS[k] });
async function press(k, settle = 250) { await keyDown(k); await sleep(60); await keyUp(k); await sleep(settle); }

const canvasHash = `(() => { const c = document.getElementById('screen');
  const d = c.getContext('2d').getImageData(0, 0, c.width, c.height).data;
  let h = 2166136261;
  for (let i = 0; i < d.length; i += 4) h = Math.imul(h ^ d[i] ^ (d[i+1] << 8) ^ (d[i+2] << 16), 16777619);
  return h >>> 0; })()`;
const hash = () => evaluate(canvasHash);
const scr = () => evaluate('Module._dw_test_get(0)');
const conOpen = () => evaluate('Module._dw_console_open()');
async function waitScr(s, tries = 50) { for (let i = 0; i < tries && await scr() !== s; ++i) await sleep(100); return await scr() === s; }

async function main() {
  let port = 0;
  for (let i = 0; i < 100 && !port; ++i) {
    try { port = parseInt(readFileSync(PORT_FILE, 'utf8').split('\n')[0], 10) || 0; } catch {}
    if (!port) await sleep(100);
  }
  let target;
  for (let i = 0; i < 50 && !target && port; ++i) {
    try {
      const list = await (await fetch(`http://127.0.0.1:${port}/json/list`)).json();
      target = list.find((t) => t.type === 'page');
    } catch { await sleep(100); }
  }
  if (!target) throw new Error('no browser on the test port');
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
  await send('Page.enable');
  await send('Runtime.enable');
  await send('Emulation.setDeviceMetricsOverride', { width: 1256, height: 844, deviceScaleFactor: 1, mobile: false });
  await send('Page.navigate', { url: pathToFileURL(PAGE).href });
  let ready = false;
  for (let i = 0; i < 100 && !ready; ++i) { await sleep(100); ready = await evaluate('typeof ready !== "undefined" && ready && typeof Module !== "undefined" && typeof Module._dw_test_get === "function"'); }
  check(ready, 'the test page loads');
  await sleep(1500);
  await press('Enter');
  check(await waitScr(SCR.PLAY), 'ENTER starts a run');
  await sleep(500);
  const runOn = () => evaluate('Module._dw_test_get(15)');
  check(await runOn() === 0, 'a run starts walking');
  await press('Shift', 300);
  check(await runOn() === 1, 'one Shift press turns running on');
  await keyDown('Shift'); await sleep(600);
  const held = await runOn();
  await keyUp('Shift'); await sleep(300);
  check(held === 0, 'the next press turns it off while still held');
  check(await runOn() === 0, 'letting go leaves it off');
  await press('Shift', 300);
  check(await runOn() === 1, 'a third press turns it on again');
  // Two quick presses are ultra speed, from running or from a walk; the next
  // single press ends it, back to a walk.
  const ultra = () => evaluate('Module._dw_test_get(21)');
  check(await ultra() === 0, 'running is not ultra speed');
  await sleep(500);
  await press('Shift', 40); await press('Shift', 40);
  await sleep(200);
  check(await ultra() === 1 && await runOn() === 1, 'two quick Shift presses turn ultra speed on');
  await sleep(500);
  await press('Shift', 40);
  await sleep(200);
  check(await ultra() === 0 && await runOn() === 0, 'one press ends ultra speed, back to a walk');
  await sleep(500);
  await press('Shift', 40); await press('Shift', 40);
  await sleep(200);
  check(await ultra() === 1, 'and two quick presses from a walk turn it on too');
  await sleep(500);
  await press('Shift', 40);
  await sleep(500);
  await press('Shift', 300);
  check(await ultra() === 0 && await runOn() === 1, 'then one slow press is plain running again');
  await press('Escape', 400);
  check(await scr() === SCR.PAUSE, 'ESC opens the pause card');
  await press('Shift', 300);
  check(await runOn() === 1, 'Shift on the pause card leaves running alone');
  const errors = consoleLines.filter((l) => /^(error|exception)/.test(l));
  check(errors.length === 0, `no errors in the console${errors.length ? ': ' + errors.join(' | ') : ''}`);
}

try {
  await main();
} catch (e) {
  check(false, 'test ran to the end: ' + e.message);
} finally {
  try { ws?.close(); } catch {}
  const gone = new Promise((r) => { if (chrome.exitCode !== null) r(); else chrome.once('exit', r); });
  chrome.kill();
  await Promise.race([gone, sleep(5000)]);
  try { rmSync(PROFILE, { recursive: true, force: true, maxRetries: 10, retryDelay: 200 }); }
  catch (e) { console.log(`note: the test profile stays in dev/ (${e.code})`); }
}
console.log(`VERDICT ${failures ? 'FAIL' : 'PASS'} (${failures} failed)`);
process.exit(failures ? 1 : 0);
