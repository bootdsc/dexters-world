// The mounts, in the real web build, headless Chromium: Z puts him on the
// chicken, jump presses on the wing's down beat fly it up, Z gets him off;
// on the lake Z puts him in the boat. PASS or FAIL per step, verdict last.
//
//   node tools/press_ride.mjs
import { spawn } from 'node:child_process';
import { mkdirSync, rmSync, writeFileSync, existsSync, readFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { findBrowser, NO_BROWSER } from './local.mjs';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const PAGE = join(ROOT, 'dev', 'web-test', 'index.html');
const SHOTS = join(ROOT, 'dev', 'shots', 'u-web');
const PROFILE = join(ROOT, 'dev', 'chrome-ride-profile');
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
  KeyF: { key: 'f', code: 'KeyF', windowsVirtualKeyCode: 70 },
  KeyM: { key: 'm', code: 'KeyM', windowsVirtualKeyCode: 77 },
  Minus: { key: '-', code: 'Minus', windowsVirtualKeyCode: 189 },
  Space: { key: ' ', code: 'Space', windowsVirtualKeyCode: 32 },
  KeyD: { key: 'd', code: 'KeyD', windowsVirtualKeyCode: 68 },
  KeyZ: { key: 'z', code: 'KeyZ', windowsVirtualKeyCode: 90 },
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
  const exec = (line) => evaluate(`(() => { const p = Module.stringToNewUTF8(${JSON.stringify(line)});
    const r = Module.UTF8ToString(Module._dw_exec(p)); Module._free(p); return r; })()`);
  const frameUs = async () => { await evaluate('Module._dw_test_get(7)'); await sleep(1500); return evaluate('Module._dw_test_get(7)'); };
  await press('Enter');
  check(await waitScr(SCR.PLAY), 'ENTER starts a run');
  await sleep(800);
  const get = (i) => evaluate(`Module._dw_test_get(${i})`);
  const S = await get(27), mid = S / 2;
  await exec('time day');
  await exec('god on');
  await exec('dist auto');
  await sleep(500);
  check(await get(47) === 0, 'he starts on foot');
  await shot('ride-start');
  await press('KeyZ', 400);
  check(await get(47) === 1, 'Z puts him on the chicken');
  await shot('ride-chicken');
  const z0 = await get(48);
  // A jump, then a press on each down beat of the wings.
  await press('Space', 100);
  let flaps = 0;
  for (let i = 0; i < 400 && flaps < 10; ++i) {
    const ph = await get(49);
    if (ph < 4 && await get(51) === 1) { await press('Space', 120); ++flaps; }
    else await sleep(15);
  }
  const z1 = await get(48);
  check(flaps === 10, `ten flaps on the beat (${flaps})`);
  check(z1 - z0 >= 60, `the chicken flew up: ${z0 / 10} to ${z1 / 10} cells`);
  await shot('ride-chicken-air');
  for (let i = 0; i < 80 && await get(51) === 1; ++i) await sleep(200);
  check(await get(51) === 0, 'it comes down again');
  await press('KeyZ', 400);
  check(await get(47) === 0, 'Z gets him off');
  await shot('ride-chicken-off');
  // The boat, on the lake.
  await exec(`tp ${mid + 60} ${mid}`);
  await sleep(900);
  await press('KeyZ', 400);
  check(await get(47) === 2, 'Z on the water puts him in the boat');
  const bx = await get(22), by = await get(23);
  await keyDown('ArrowUp'); await sleep(2500); await keyUp('ArrowUp');
  await sleep(300);
  const moved = Math.abs(await get(22) - bx) + Math.abs(await get(23) - by);
  check(moved >= 6, `the boat sails: ${moved} cells in 2.5 s`);
  await shot('ride-boat');
  await press('KeyZ', 400);
  check(await get(47) === 0, 'Z gets him out');
  await shot('ride-boat-left');
  // The cloud kingdom: up from the island on the chicken.
  await exec(`tp ${mid} ${mid}`);
  await sleep(900);
  await shot('ride-island');
  await press('KeyZ', 400);
  check(await get(47) === 1, 'on the chicken on the island');
  await press('Space', 100);
  for (let i = 0; i < 1500 && await scr() !== 14; ++i) {
    const ph = await get(49);
    if (ph < 4 && await get(51) === 1) await press('Space', 120);
    else await sleep(15);
  }
  check(await scr() === 14, 'flying up over the island reaches the cloud kingdom');
  await sleep(600);
  await shot('cloud-ready');
  for (let i = 0; i < 300 && await get(52) === 0; ++i) await sleep(50);
  check(await get(52) === 1 && await get(53) === 1, 'gate 1 starts the round with a point');
  // Fly it: flap whenever the chicken is below the middle of the gap ahead.
  for (let i = 0; i < 2500 && await get(52) === 1 && await get(53) < 6; ++i) {
    if (await get(54) > await get(55) + 8) await press('Space', 30);
    else await sleep(10);
  }
  const gates = await get(53);
  check(gates >= 4, `gates flown through: ${gates}`);
  await shot('cloud-fly');
  for (let i = 0; i < 200 && await get(52) !== 2; ++i) await sleep(50);
  check(await get(52) === 2, 'left alone it comes down and the round is over');
  await sleep(1200);
  await shot('cloud-over');
  await press('Escape', 600);
  check(await scr() === SCR.PLAY, 'ESC goes back to the world');
  check(await get(56) >= gates, `the best is kept: ${await get(56)}`);
  console.log('shots: ' + SHOTS);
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
