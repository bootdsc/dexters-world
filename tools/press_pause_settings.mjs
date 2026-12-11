// Presses every row of the pause card and the Settings card in the real web
// build (dev/web-test/index.html), in headless Chromium.
//
//   node tools/press_pause_settings.mjs
//
// Every step prints PASS or FAIL; the last line is the verdict, and the exit
// code is 1 on any failure. Screenshots go to dev/shots/u-web/. The browser
// gets its own profile under dev/ and port 0, and is closed at the end.
import { spawn } from 'node:child_process';
import { mkdirSync, rmSync, writeFileSync, existsSync, readFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { findBrowser, NO_BROWSER } from './local.mjs';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const PAGE = join(ROOT, 'dev', 'web-test', 'index.html');
const SHOTS = join(ROOT, 'dev', 'shots', 'u-web');
const PROFILE = join(ROOT, 'dev', 'chrome-press-profile');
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
  // The default distance is 360; this script steps it from Auto.
  await evaluate(`(() => { const p = Module.stringToNewUTF8('dist auto'); Module._dw_exec(p); Module._free(p); })()`);
  await sleep(800);
  await sleep(500);

  // ---- the pause card -------------------------------------------------------------
  await press('Escape', 400);
  check(await scr() === SCR.PAUSE, 'ESC opens the pause card');
  const p0 = await hash();
  await shot('pause-resume');
  await sleep(800);
  check(await hash() === p0, 'the world behind the pause card stands still');
  // The browser's card: Resume, Save game, Load game, Settings, Mod menu,
  // Controls, New world, Quit to title (ui::pauseItems with files).
  for (let i = 0; i < 3; ++i) await press('ArrowDown');
  const pSettings = await hash();
  check(pSettings !== p0, 'down, past Save game and Load game, moves to Settings');
  await shot('pause-settings');

  // ---- Settings ---------------------------------------------------------------------
  await press('Enter', 400);
  const s0 = await hash();
  check(s0 !== pSettings && await scr() === SCR.PAUSE, 'ENTER on Settings opens the Settings card');
  await shot('settings-sound');
  await press('ArrowRight');
  const s1 = await hash();
  check(s1 !== s0, 'right on Sound changes it');
  await shot('settings-sound-off');
  await press('ArrowLeft');
  check(await hash() === s0, 'left on Sound changes it back');
  await press('Enter');
  check(await hash() === s1, 'ENTER on Sound toggles it');
  await press('Enter');
  check(await hash() === s0, 'ENTER on Sound toggles it back');

  await press('ArrowDown');
  const m0 = await hash();
  check(m0 !== s0, 'down moves to Music');
  await shot('settings-music');
  await press('ArrowLeft');
  const m1 = await hash();
  check(m1 !== m0, 'left on Music changes it');
  await press('ArrowRight');
  check(await hash() === m0, 'right on Music changes it back');

  await press('ArrowDown', 1500);
  const d0 = await hash();
  check(d0 !== m0, 'down moves to Draw distance');
  await shot('settings-dist-auto');
  await press('ArrowLeft', 1500);
  check(await hash() === d0, 'left on Draw distance stops at Auto');
  await press('ArrowRight', 1500);
  const d1 = await hash();
  check(d1 !== d0, 'right on Draw distance steps to 12');
  await shot('settings-dist-12');
  await press('ArrowLeft', 2500);
  const d2 = await hash();
  check(d2 !== d1, 'left on Draw distance steps back');
  console.log(`note: back at Auto the picture ${d2 === d0 ? 'matches' : 'differs from'} the first Auto frame (fog settling)`);
  await shot('settings-dist-back');

  await press('ArrowDown');
  const t0 = await hash();
  check(t0 !== d2, 'down moves to Turn speed');
  await press('ArrowRight');
  const t1 = await hash();
  check(t1 !== t0, 'right on Turn speed steps to Fast');
  await shot('settings-turn-fast');
  await press('ArrowRight');
  check(await hash() === t1, 'right on Fast stops at the end');
  await press('ArrowLeft');
  check(await hash() === t0, 'left on Turn speed steps back to Normal');
  await press('ArrowLeft');
  const t2 = await hash();
  check(t2 !== t0, 'left on Turn speed steps to Slow');
  await press('ArrowLeft');
  check(await hash() === t2, 'left on Slow stops at the end');
  await press('Enter');
  check(await hash() === t0, 'ENTER on Turn speed steps forward');
  await press('Enter');
  await press('Enter');
  check(await hash() === t2, 'ENTER past Fast goes round to Slow');
  await press('ArrowRight');
  check(await hash() === t0, 'right back to Normal');

  // Back is the last row; Minimap, then Your pictures and Your music (the
  // browser can pick files) sit above it, and down wraps past the end.
  for (let i = 0; i < 4; ++i) await press('ArrowDown');
  const b0 = await hash();
  check(b0 !== t0, 'down moves to Back');
  await shot('settings-back');
  await press('ArrowLeft');
  check(await hash() === b0, 'left on Back does nothing');
  await press('Enter', 400);
  check(await hash() === pSettings && await scr() === SCR.PAUSE, 'ENTER on Back returns to the pause card on Settings');
  await press('Enter', 400);
  await press('Escape', 400);
  check(await hash() === pSettings && await scr() === SCR.PAUSE, 'ESC in Settings returns to the pause card on Settings');

  // ---- Mod menu ---------------------------------------------------------------------
  await press('ArrowDown');
  const mod = await hash();
  check(mod !== pSettings, 'down moves to Mod menu');
  await press('Enter', 400);
  check(await conOpen() === 1 && await scr() === SCR.PAUSE, 'ENTER on Mod menu opens the console');
  await shot('mod-console');
  await press('Escape', 400);
  check(await conOpen() === 0 && await scr() === SCR.PAUSE, 'ESC in the console returns to the pause card');
  await sleep(300);
  check(await hash() === mod, 'the pause card is back on Mod menu');
  await shot('mod-back');

  // ---- Controls, Resume -------------------------------------------------------------
  await press('ArrowDown');
  await press('Enter', 400);
  check(await scr() === SCR.CONTROLS, 'ENTER on Controls opens the controls card');
  const keysCard = await hash();
  await shot('controls-keys');
  await press('Escape', 400);
  check(await scr() === SCR.PAUSE, 'ESC on the controls card returns to the pause card');
  await press('Escape', 400);
  check(await scr() === SCR.PLAY, 'ESC on the pause card resumes');

  // T in play still opens the console, and ESC there goes back to play.
  await press('KeyT', 400);
  check(await conOpen() === 1 && await scr() === SCR.PLAY, 'T opens the console in play');
  await press('Escape', 400);
  check(await conOpen() === 0 && await scr() === SCR.PLAY, 'ESC in the console from T returns to play');

  // ---- the touch page's controls card -----------------------------------------------
  await evaluate(`document.body.classList.add('touch'); layout();`);
  await sleep(300);
  await press('Escape', 400);
  for (let i = 0; i < 5; ++i) await press('ArrowDown');
  await press('Enter', 400);
  check(await scr() === SCR.CONTROLS, 'the controls card opens on the touch page');
  await sleep(300);
  check(await hash() !== keysCard, 'the touch page shows the pad names');
  await shot('controls-touch');
  await press('Escape', 400);
  await press('Escape', 400);
  check(await scr() === SCR.PLAY, 'back in play');

  // ---- New world, Quit to title -----------------------------------------------------
  await press('Escape', 400);
  for (let i = 0; i < 6; ++i) await press('ArrowDown');
  const newRow = await hash();
  await press('Enter', 400);
  check(await hash() !== newRow && await scr() === SCR.PAUSE, 'ENTER on New world opens the World size card');
  await shot('world-size');
  await press('Enter', 200);
  check(await scr() !== SCR.PAUSE, 'ENTER on a size leaves the pause card');
  check(await waitScr(SCR.PLAY), 'the new world loads and plays');
  await sleep(500);
  await press('Escape', 400);
  for (let i = 0; i < 7; ++i) await press('ArrowDown');
  await shot('pause-quit');
  await press('Enter', 400);
  check(await waitScr(SCR.TITLE), 'ENTER on Quit to title goes to the title');

  // Settings are kept in memory only.
  const stored = await evaluate(`(() => { let n = 0; try { n = localStorage.length + sessionStorage.length; } catch (e) {} return n + document.cookie.length; })()`);
  check(stored === 0, `no browser storage (${stored})`);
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
