// Drives web/dist/index.html in headless Chromium and checks it plays.
//
//   node web/test_web.mjs
//
// Every step prints PASS or FAIL; the last line is the verdict, and the exit
// code is 1 on any failure. Screenshots go to dev/shots/ (gitignored). The
// browser gets its own profile under dev/, its own port, and is closed at the
// end whatever happens.
import { spawn } from 'node:child_process';
import { mkdirSync, rmSync, writeFileSync, existsSync, readFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { findBrowser, NO_BROWSER } from '../tools/local.mjs';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const PAGE = join(ROOT, 'web', 'dist', 'index.html');
// The same game with two test hooks, for the shop and the world ender.
const TEST_PAGE = join(ROOT, 'dev', 'web-test', 'index.html');
const SHOTS = join(ROOT, 'dev', 'shots');
const PROFILE = join(ROOT, 'dev', 'chrome-test-profile');
// DW_CHROME (the environment or local.env), else one found installed.
const CHROME = findBrowser();
if (!CHROME) { console.log(NO_BROWSER); console.log('VERDICT FAIL'); process.exit(1); }
// Port 0: Chrome picks a free port and writes it to DevToolsActivePort in the
// profile. A fixed port let two copies of this test, run side by side, drive
// one browser between them.
const PORT = 0;
const PORT_FILE = join(PROFILE, 'DevToolsActivePort');

let failures = 0;
const check = (ok, what) => { console.log(`${ok ? 'PASS' : 'FAIL'} ${what}`); if (!ok) ++failures; };
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

if (!existsSync(PAGE) || !existsSync(TEST_PAGE)) { console.log('FAIL no build: run python web/build.py'); console.log('VERDICT FAIL'); process.exit(1); }
mkdirSync(SHOTS, { recursive: true });
rmSync(PROFILE, { recursive: true, force: true });

const chrome = spawn(CHROME, [
  '--headless=new', '--mute-audio', `--remote-debugging-port=${PORT}`,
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
// Browser events a step waits for: the event's params, or null after ms.
const waiters = [];
let choosers = 0;                     // file pickers the page has opened
function waitEvent(method, ms) {
  return new Promise((res) => {
    const w = { method, res };
    waiters.push(w);
    setTimeout(() => { const i = waiters.indexOf(w); if (i >= 0) { waiters.splice(i, 1); res(null); } }, ms);
  });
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
async function viewport(w, h, mobile) {
  await send('Emulation.setDeviceMetricsOverride', { width: w, height: h, deviceScaleFactor: 1, mobile });
  await send('Emulation.setTouchEmulationEnabled', { enabled: mobile, maxTouchPoints: 5 });
}
// Key presses by DOM code, the way a real keyboard sends them.
const KEYS = {
  Enter: { key: 'Enter', code: 'Enter', windowsVirtualKeyCode: 13 },
  ArrowUp: { key: 'ArrowUp', code: 'ArrowUp', windowsVirtualKeyCode: 38 },
  ArrowLeft: { key: 'ArrowLeft', code: 'ArrowLeft', windowsVirtualKeyCode: 37 },
  ArrowRight: { key: 'ArrowRight', code: 'ArrowRight', windowsVirtualKeyCode: 39 },
  ArrowDown: { key: 'ArrowDown', code: 'ArrowDown', windowsVirtualKeyCode: 40 },
  KeyD: { key: 'd', code: 'KeyD', windowsVirtualKeyCode: 68 },
  Digit0: { key: '0', code: 'Digit0', windowsVirtualKeyCode: 48 },
  KeyW: { key: 'w', code: 'KeyW', windowsVirtualKeyCode: 87 },
  KeyA: { key: 'a', code: 'KeyA', windowsVirtualKeyCode: 65 },
  KeyT: { key: 't', code: 'KeyT', windowsVirtualKeyCode: 84 },
  Escape: { key: 'Escape', code: 'Escape', windowsVirtualKeyCode: 27 },
};
const keyDown = (k) => send('Input.dispatchKeyEvent', { type: 'keyDown', ...KEYS[k] });
const keyUp = (k) => send('Input.dispatchKeyEvent', { type: 'keyUp', ...KEYS[k] });
async function press(k, ms = 60) { await keyDown(k); await sleep(ms); await keyUp(k); }

// A cheap fingerprint of the canvas: changes when the picture does.
const canvasHash = `(() => { const c = document.getElementById('screen');
  const d = c.getContext('2d').getImageData(0, 0, c.width, c.height).data;
  let h = 2166136261, lit = 0;
  for (let i = 0; i < d.length; i += 4) { h = Math.imul(h ^ d[i] ^ (d[i+1] << 8) ^ (d[i+2] << 16), 16777619); if (d[i] + d[i+1] + d[i+2] > 30) ++lit; }
  return { h: h >>> 0, lit }; })()`;

// Frames drawn over a second, counted from the page's own blit.
const fpsProbe = `new Promise((res) => { let n = 0; const o = Module.dwBlit;
  Module.dwBlit = function () { ++n; return o.apply(this, arguments); };
  setTimeout(() => { Module.dwBlit = o; res(n); }, 1000); })`;

// The player's own files, made here for each run: pictures as 24-bit BMP,
// colorAt(x, y) with y from the top, and tones as 16-bit WAV.
function bmp(w, h, colorAt) {
  const row = (w * 3 + 3) & ~3, size = 54 + row * h;
  const b = Buffer.alloc(size);
  b.write('BM', 0); b.writeUInt32LE(size, 2); b.writeUInt32LE(54, 10);
  b.writeUInt32LE(40, 14); b.writeInt32LE(w, 18); b.writeInt32LE(h, 22);
  b.writeUInt16LE(1, 26); b.writeUInt16LE(24, 28); b.writeUInt32LE(row * h, 34);
  for (let y = 0; y < h; ++y) {
    for (let x = 0; x < w; ++x) {
      const [r, g, bl] = colorAt(x, h - 1 - y);      // rows are stored bottom first
      const o = 54 + y * row + x * 3;
      b[o] = bl; b[o + 1] = g; b[o + 2] = r;
    }
  }
  return b;
}
function wav(hz, seconds) {
  const rate = 8000, n = Math.round(rate * seconds), b = Buffer.alloc(44 + n * 2);
  b.write('RIFF', 0); b.writeUInt32LE(36 + n * 2, 4); b.write('WAVE', 8);
  b.write('fmt ', 12); b.writeUInt32LE(16, 16); b.writeUInt16LE(1, 20); b.writeUInt16LE(1, 22);
  b.writeUInt32LE(rate, 24); b.writeUInt32LE(rate * 2, 28); b.writeUInt16LE(2, 32); b.writeUInt16LE(16, 34);
  b.write('data', 36); b.writeUInt32LE(n * 2, 40);
  for (let i = 0; i < n; ++i) b.writeInt16LE(Math.round(8000 * Math.sin(2 * Math.PI * hz * i / rate)), 44 + i * 2);
  return b;
}

// Red, yellow and green in the middle of the picture, where the frame on the
// test wall lands, with where each sits (mean x and y, canvas pixels). Blue
// is what the square crop should have cut away. The frame is lit like its
// block, so on a shaded face full red reads about 80: the tests are ratios.
const frameColors = `(() => { const c = document.getElementById('screen');
  const x0 = 60, y0 = 40, w = 360, h = 240;            // under the chat, over the bar
  const d = c.getContext('2d').getImageData(x0, y0, w, h).data;
  const n = { red: 0, yellow: 0, green: 0, blue: 0 }, sx = { red: 0, yellow: 0, green: 0 }, sy = { red: 0, yellow: 0, green: 0 };
  for (let i = 0, p = 0; i < d.length; i += 4, ++p) {
    const r = d[i], g = d[i + 1], b = d[i + 2];
    let k = null;
    if (r > 40 && g < 0.4 * r && b < 0.4 * r) k = 'red';
    else if (r > 40 && g > 0.85 * r && g < 1.2 * r && b < 0.4 * g) k = 'yellow';
    else if (g > 30 && r < 0.6 * g && b < 0.6 * g) k = 'green';
    else if (b > 40 && r < 0.5 * b && g < 0.5 * b) ++n.blue;
    if (!k) continue;
    ++n[k]; sx[k] += x0 + p % w; sy[k] += y0 + Math.floor(p / w);
  }
  const at = (k) => n[k] ? [Math.round(sx[k] / n[k]), Math.round(sy[k] / n[k])] : null;
  return { ...n, redAt: at('red'), yellowAt: at('yellow'), greenAt: at('green') }; })()`;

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
    if (m.method === 'Page.fileChooserOpened') ++choosers;
    const i = m.method ? waiters.findIndex((w) => w.method === m.method) : -1;
    if (i >= 0) waiters.splice(i, 1)[0].res(m.params);
  });
  await send('Page.enable');
  await send('Runtime.enable');

  // ---- desktop, the owner's window --------------------------------------------
  await viewport(1256, 844, false);
  await send('Page.navigate', { url: pathToFileURL(PAGE).href });
  let ready = false;
  for (let i = 0; i < 100 && !ready; ++i) { await sleep(100); ready = await evaluate('typeof ready !== "undefined" && ready'); }
  check(ready, 'page loads and the game starts');
  await sleep(1500);                          // past the 1 s boot splash
  const title = await evaluate(canvasHash);
  check(title.lit > 2000, `title screen is drawn (${title.lit} lit pixels)`);
  await shot('desktop-1256-title');

  await press('Enter');
  await sleep(3000);                          // the loading screen, then play
  const play0 = await evaluate(canvasHash);
  check(play0.h !== title.h, 'ENTER leaves the title for the world');
  const px = await evaluate(`[document.getElementById('screen').width, document.getElementById('screen').height].join('x')`);
  check(px === '480x320', `the browser draws at twice the board's pixels (${px})`);
  await shot('desktop-1256-play');

  await keyDown('ArrowUp'); await keyDown('ArrowLeft');
  await sleep(1000);
  const fps = await evaluate(fpsProbe);
  await keyUp('ArrowUp'); await keyUp('ArrowLeft');
  const play1 = await evaluate(canvasHash);
  check(play1.h !== play0.h, 'walking and turning moves the view');
  check(fps >= 30, `frames drawn per second while moving, headless and no GPU: ${fps}`);
  await shot('desktop-1256-walked');

  await keyDown('KeyW'); await sleep(1500); await keyUp('KeyW');
  await shot('desktop-1256-mined');

  await press('Escape');
  await sleep(300);
  await shot('desktop-1256-pause');
  const pause = await evaluate(canvasHash);
  check(pause.h !== play1.h, 'ESC opens the pause card');
  await press('Escape');

  await viewport(1920, 1080, false);
  await evaluate('layout()');
  await sleep(300);
  await shot('desktop-1920-play');
  const big = await evaluate(`(() => { const r = document.getElementById('screen').getBoundingClientRect(); return [r.width, r.height]; })()`);
  check(Math.abs(big[0] / big[1] - 1.5) < 0.01 && big[1] >= 1000, `picture fills 1920x1080 at 3:2 (${big.map(Math.round).join('x')})`);

  // ---- iPad landscape, touch ------------------------------------------------------
  await viewport(1180, 820, true);
  await send('Page.reload');
  ready = false;
  for (let i = 0; i < 100 && !ready; ++i) { await sleep(100); ready = await evaluate('typeof ready !== "undefined" && ready'); }
  await evaluate(`document.body.classList.add('touch'); layout();`);
  await sleep(1500);                          // past the boot splash
  const padShown = await evaluate(`getComputedStyle(document.getElementById('pad')).display !== 'none'`);
  check(padShown, 'touch buttons show on a touch screen');
  await shot('ipad-landscape-title');

  // Tap OK, then hold forward, by touch on the buttons' centres.
  const centre = (id) => evaluate(`(() => { const r = document.getElementById('${id}').getBoundingClientRect(); return [r.x + r.width / 2, r.y + r.height / 2]; })()`);
  async function touchHold(id, ms) {
    const [x, y] = await centre(id);
    await send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints: [{ x, y }] });
    await sleep(ms);
    await send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
  }
  const t0 = await evaluate(canvasHash);
  await touchHold('b-ok', 80);
  await sleep(3000);                          // the loading screen, then play
  const t1 = await evaluate(canvasHash);
  check(t1.h !== t0.h, 'tapping OK starts the game');
  await touchHold('b-up', 900);
  const t2 = await evaluate(canvasHash);
  check(t2.h !== t1.h, 'holding the forward button walks');
  await shot('ipad-landscape-play');

  // Hotbar tap on slot 3: the middle of the third cell, in canvas pixels
  // (480x320, hud.h since version 2: ten slots of 32 at 62 + 36i, row 282).
  const slotPt = await evaluate(`(() => { const r = document.getElementById('screen').getBoundingClientRect();
    const s = r.width / 480; return [r.x + (62 + 2 * 36 + 16) * s, r.y + (282 + 16) * s]; })()`);
  await send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints: [{ x: slotPt[0], y: slotPt[1] }] });
  await sleep(60);
  await send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
  await sleep(300);
  await shot('ipad-landscape-slot3');

  // ---- iPad portrait --------------------------------------------------------------
  await viewport(820, 1180, true);
  await evaluate('layout()');
  await sleep(300);
  await shot('ipad-portrait-play');
  const overlap = await evaluate(`(() => { const c = document.getElementById('screen').getBoundingClientRect();
    return [...document.querySelectorAll('#pad .btn')].filter((b) => { const r = b.getBoundingClientRect();
      return r.top < c.bottom && r.bottom > c.top && r.left < c.right && r.right > c.left; }).map((b) => b.id); })()`);
  check(overlap.length === 0, `portrait: no button covers the picture ${overlap.join(' ')}`);

  // ---- the points mod, on the test page ---------------------------------------------
  // Screens as app_internal.h numbers them.
  const SCR = { PLAY: 1, GONE: 8 };   // 7 was the shop screen, retired
  const get = (what) => evaluate(`Module._dw_test_get(${what})`);
  await viewport(1256, 844, false);
  await send('Page.navigate', { url: pathToFileURL(TEST_PAGE).href });
  ready = false;
  // The test page's own hook, not just a ready flag: right after navigate the
  // previous page can still answer.
  for (let i = 0; i < 100 && !ready; ++i) { await sleep(100); ready = await evaluate('typeof ready !== "undefined" && ready && typeof Module !== "undefined" && typeof Module._dw_test_get === "function"'); }
  check(ready, 'the test page loads');
  await sleep(1500);                          // past the boot splash
  await press('Enter');
  for (let i = 0; i < 50 && await get(0) !== SCR.PLAY; ++i) await sleep(100);
  check(await get(0) === SCR.PLAY, 'ENTER starts a run on the test page');
  await sleep(300);                           // the new screen ignores keys for 8 frames
  // A tap on the third hotbar cell, in canvas pixels, picks slot 3.
  await evaluate('Module._dw_tap(62 + 2 * 36 + 16, 282 + 16)');
  await sleep(300);
  check(await get(8) === 2, 'a tap on the third hotbar cell picks slot 3');
  await evaluate('Module._dw_tap(62 + 16, 282 + 16)');     // and back to slot 1
  await sleep(300);
  check(await get(8) === 0, 'a tap on the first hotbar cell picks slot 1');
  check(await get(1) === 0, 'a run starts on 0 points');

  // Work list A4: what a frame costs in the browser, standing and then
  // walking and turning. Printed, not judged: headless with no GPU varies.
  await get(7);
  await sleep(1000);
  const usStand = await get(7);
  await keyDown('ArrowUp'); await keyDown('ArrowLeft');
  await sleep(1000);
  await get(7);
  await sleep(1000);
  const usMove = await get(7);
  await keyUp('ArrowUp'); await keyUp('ArrowLeft');
  console.log(`MEASURE browser app frame: standing ${usStand} us, walking and turning ${usMove} us`);
  check(usStand > 0 && usMove > 0, `frame time reads in the test build (${usStand}, ${usMove} us)`);

  // The village: four villagers, one ahead, and he says welcome in the chat
  // with his bubble up. Shot at his window and at 1080.
  check(await get(6) === 4, `a run starts with four villagers (${await get(6)})`);
  for (let i = 0; i < 40 && await get(5) < 1; ++i) await sleep(100);
  check(await get(5) >= 1, 'a villager says welcome in the chat');
  await shot('mod-village-1256');
  await viewport(1920, 1080, false);
  await evaluate('layout()');
  await sleep(300);
  await shot('mod-village-1920');
  await viewport(1256, 844, false);
  await evaluate('layout()');
  await sleep(300);

  // The spawner is on key 0 since version 2. Look down a little, use it,
  // walk into the portal.
  await press('Digit0');
  await keyDown('KeyD'); await sleep(250); await keyUp('KeyD');
  await sleep(100);
  await press('KeyW');
  await sleep(300);
  check(await get(4) === 1, 'the shop spawner opens a portal');
  await shot('mod-portal');
  await keyDown('ArrowUp');
  for (let i = 0; i < 40 && await get(16) !== 1; ++i) await sleep(100);
  await keyUp('ArrowUp');
  check(await get(16) === 1, 'walking into the portal lands in the shop room');
  await sleep(300);
  await shot('mod-shoproom');

  // The first stand, the XL pickaxe, too poor; then rich.
  await evaluate('Module._dw_test_points(0)');
  await evaluate('Module._dw_test_stand(0)');
  await sleep(300);
  check(await get(17) === 0, `aimed at the first stand (${await get(17)})`);
  check(await get(43) === 1 && await get(42) === 1, 'in the shop, the shop tune plays');
  await shot('mod-stand-poor');
  await evaluate('Module._dw_test_points(20000)');
  await press('KeyW');
  await sleep(200);
  check(await get(1) === 20000 - 5, `buying the XL pickaxe costs 5 points (${await get(1)})`);
  await shot('mod-stand-bought');
  // The last stand, along the back: the world ender.
  await evaluate('Module._dw_test_stand(8)');
  await sleep(300);
  check(await get(17) === 8, `aimed at the last stand (${await get(17)})`);
  await shot('mod-stand-ender');
  await press('KeyW');
  await sleep(200);
  check(await get(1) === 20000 - 5 - 10000, `buying the world ender costs 10000 (${await get(1)})`);
  check(await get(2) === 120 + 9, 'the world ender is in his hand');
  // Onto the pad: back to the portal.
  await evaluate('Module._dw_test_stand(-1)');
  for (let i = 0; i < 20 && await get(16) !== 0; ++i) await sleep(100);
  check(await get(16) === 0, 'the pad takes him back out');
  await sleep(200);
  check(await get(42) === 0, 'and the shop tune stops');
  check(await get(0) === SCR.PLAY, 'still playing after the shop');
  await shot('mod-holding-ender');

  await press('KeyW');
  await sleep(500);
  check(await get(3) === 1, 'the world ender goes off');
  await shot('mod-grid');
  for (let i = 0; i < 40 && await get(0) !== SCR.GONE; ++i) await sleep(100);
  check(await get(0) === SCR.GONE, 'the sign goes up after the grid');
  await shot('mod-gone-1256');
  await viewport(1920, 1080, false);
  await evaluate('layout()');
  await sleep(300);
  await shot('mod-gone-1920');
  await viewport(1256, 844, false);
  await evaluate('layout()');
  await press('Enter');
  for (let i = 0; i < 50 && await get(0) !== SCR.PLAY; ++i) await sleep(100);
  check(await get(0) === SCR.PLAY && await get(3) === 0, 'RESTART brings the world back');
  check(await get(1) === 0, 'RESTART resets the points');
  check(await get(6) === 4, `RESTART brings the villagers back (${await get(6)})`);
  await shot('mod-restarted');

  // ---- his own pictures, his own music, the console's keyboard -------------------
  // The pickers open from dw_test_arm (main_web.cpp): the next ENTER the game
  // reads does what the Settings card's "Your pictures" and "Your music" rows
  // and the pause card's Mod menu row will, in the same frame a row would. The
  // file chooser is caught by DevTools and answered with files made here.
  const FILES = dirname(TEST_PAGE);
  const PIC_WIDE = join(FILES, 'pic-wide.bmp'), PIC_TALL = join(FILES, 'pic-tall.bmp');
  const TONE_A = join(FILES, 'tone-a.wav'), TONE_B = join(FILES, 'tone-b.wav');
  const BLUE = [0, 0, 255];
  // 200x120: the middle 120 square is red on the left, yellow on the right and
  // green along the bottom; the blue sides are what the crop cuts away.
  writeFileSync(PIC_WIDE, bmp(200, 120, (x, y) => x < 40 || x >= 160 ? BLUE : y >= 90 ? [0, 200, 0] : x < 100 ? [255, 0, 0] : [255, 255, 0]));
  writeFileSync(PIC_TALL, bmp(90, 150, (x, y) => y < 30 || y >= 120 ? BLUE : [0, 200, 200]));
  writeFileSync(TONE_A, wav(440, 1.2));
  writeFileSync(TONE_B, wav(660, 1.2));
  await send('Page.setInterceptFileChooserDialog', { enabled: true });
  const SCR_PAUSE = 2;
  const focused = () => evaluate(`document.activeElement === document.getElementById('con-in')`);
  const arm = (what) => evaluate(`Module._dw_test_arm(${what})`);

  // Pictures, from a key: the picker opens inside the key's activation.
  check(await get(9) === 0 && await get(11) === -1, 'a run starts with no pictures and no frame on the bar');
  let fc = waitEvent('Page.fileChooserOpened', 3000);
  await arm(1);
  await press('Enter');
  let chooser = await fc;
  check(!!chooser && chooser.mode === 'selectMultiple', `a key opens the picture picker at once, several files allowed (${chooser?.mode})`);
  if (chooser) await send('DOM.setFileInputFiles', { files: [PIC_WIDE, PIC_TALL], backendNodeId: chooser.backendNodeId });
  for (let i = 0; i < 30 && await get(9) !== 2; ++i) await sleep(100);
  check(await get(9) === 2, `two pictures picked are held (${await get(9)})`);
  const frameSlot = await get(11);
  check(frameSlot >= 0, `the frame goes on his bar (slot ${frameSlot + 1})`);
  await evaluate('Module._dw_test_wall()');
  await sleep(300);
  const bare = await evaluate(frameColors);
  await evaluate(`Module._dw_tap(62 + 36 * ${frameSlot} + 16, 282 + 16)`);
  await sleep(300);
  check(await get(8) === frameSlot, 'a tap on its cell puts the frame in his hand');
  await press('KeyA');
  await sleep(400);
  check(await get(10) === 1, `BUILD hangs the frame on the wall (${await get(10)} hung)`);
  const hung = await evaluate(frameColors);
  console.log(`MEASURE frame colors: before ${JSON.stringify(bare)} after ${JSON.stringify(hung)}`);
  check(hung.red - bare.red > 500 && hung.yellow - bare.yellow > 500, `his first picture is on the frame (red ${hung.red}, yellow ${hung.yellow} pixels)`);
  check(!!hung.redAt && !!hung.yellowAt && hung.redAt[0] < hung.yellowAt[0], `the picture reads the right way round, red left of yellow (${hung.redAt} / ${hung.yellowAt})`);
  check(!!hung.greenAt && !!hung.redAt && hung.greenAt[1] > hung.redAt[1], `the picture reads the right way up, green along the bottom (${hung.greenAt})`);
  check(hung.blue - bare.blue < 20, `the square crop cut the blue sides away (${hung.blue - bare.blue} blue pixels)`);
  await shot('pictures-frame-1256');
  await viewport(1920, 1080, false);
  await evaluate('layout()');
  await sleep(300);
  await shot('pictures-frame-1920');
  await viewport(1256, 844, false);
  await evaluate('layout()');
  await sleep(300);

  // His music, from a key: shuffled, looped, over the game's sound effects,
  // with the day music off while it plays.
  await evaluate(`(() => { window.calls = new Array(8).fill(0); window.ended = 0;
    const a = Module.dwAudio;
    for (const f of ['voice', 'sample']) { const o = a[f]; a[f] = function (ch) { ++calls[ch]; return o.apply(this, arguments); }; }
    music.el.addEventListener('ended', () => ++ended); })()`);
  const callsNow = () => evaluate('calls.slice()');
  const zero = () => evaluate('calls.fill(0), 0');
  const dayNotes = (c) => c[4] + c[5];
  await zero();
  await sleep(3000);
  const before = await callsNow();
  check(dayNotes(before) > 0, `the game's day music plays before his (${dayNotes(before)} notes in 3 s)`);
  check(await get(12) === 0 && await get(13) === 0, 'no music of his before he picks any');
  fc = waitEvent('Page.fileChooserOpened', 3000);
  await arm(2);
  await press('Enter');
  chooser = await fc;
  check(!!chooser && chooser.mode === 'selectMultiple', 'a key opens the music picker at once');
  if (chooser) await send('DOM.setFileInputFiles', { files: [TONE_A, TONE_B], backendNodeId: chooser.backendNodeId });
  await sleep(500);
  await zero();
  const m0 = await evaluate('({ paused: music.el.paused, t: music.el.currentTime })');
  await sleep(300);
  const m1 = await evaluate('({ paused: music.el.paused, t: music.el.currentTime })');
  check(!m0.paused && !m1.paused && m1.t !== m0.t, `his music plays (${m0.t.toFixed(2)} s, then ${m1.t.toFixed(2)} s)`);
  check(await get(12) === 1 && await get(13) === 2, `ownMusicOn and two tracks held (${await get(12)}, ${await get(13)})`);
  await keyDown('KeyW'); await sleep(1500); await keyUp('KeyW');
  await sleep(1500);
  const during = await callsNow();
  check(dayNotes(during) === 0, `the day music is off while his plays (${dayNotes(during)} notes in 3 s)`);
  check(during[0] + during[1] + during[2] + during[3] > 0, `the game's sound effects still play over it (${during.slice(0, 4).join(' ')})`);
  const looped = await evaluate('({ ended, paused: music.el.paused })');
  check(looped.ended >= 2 && !looped.paused, `the next track follows, and the list goes round again (${looped.ended} tracks ended)`);
  const oldUrls = await evaluate('music.urls.slice()');
  await evaluate('Module._dw_test_music_off()');
  await sleep(200);
  check(await evaluate('music.el.paused') && await get(12) === 0 && await get(13) === 0, 'musicOff stops his music and forgets the list');
  check(await evaluate(`fetch('${oldUrls[0]}').then(() => 'kept', () => 'gone')`) === 'gone', 'musicOff lets go of the files (object URLs revoked)');
  await zero();
  await sleep(3000);
  const after = await callsNow();
  check(dayNotes(after) > 0, `the day music comes back after (${dayNotes(after)} notes in 3 s)`);

  // The console's keyboard. No CMD button on the pad; on a keyboard screen the
  // hidden field stays out of it.
  check(await evaluate(`!document.getElementById('b-con') && !document.querySelector('#pad [data-key="22"]')`), 'the touch pad has no CMD button');
  await press('KeyT');
  await sleep(300);
  check(await get(14) === 1 && !await focused(), 'T opens the console on a keyboard screen, no on-screen keyboard');
  await press('Escape');
  await sleep(300);
  check(await get(14) === 0, 'ESC closes it');

  // On a touch screen: the console raises the keyboard whichever way it opens.
  await viewport(1256, 844, true);
  await evaluate(`document.body.classList.add('touch'); layout();`);
  await sleep(300);
  check(await evaluate(`!!document.getElementById('b-pause') && getComputedStyle(document.getElementById('pad')).display !== 'none'`), 'the PAUSE button stays on the pad');
  await press('KeyT');
  await sleep(300);
  check(await get(14) === 1 && await focused(), 'T opens the console on a touch screen and focuses the text field');
  await press('Escape');
  await sleep(300);
  check(await get(14) === 0 && !await focused(), 'ESC closes it and the field lets go');

  // Activation: idle past Chromium's 5 s, a picker asked for has none.
  const centreOf = (id) => evaluate(`(() => { const r = document.getElementById('${id}').getBoundingClientRect(); return [r.x + r.width / 2, r.y + r.height / 2]; })()`);
  const fingerDown = async (id) => { const [x, y] = await centreOf(id); await send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints: [{ x, y }] }); };
  const fingerUp = () => send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
  await sleep(5600);
  check(await evaluate('navigator.userActivation.isActive') === false, 'after 5 s idle the page holds no user activation');
  let seen = choosers;
  await evaluate(`document.getElementById('pic-in').click()`);
  await sleep(600);
  check(choosers === seen, 'Chromium opens no picker without a press behind it');
  const waits0 = await evaluate('Module.dwFiles.waits');
  await arm(1);
  await fingerDown('b-ok');
  await sleep(300);
  check(choosers === seen && await evaluate('Module.dwFiles.waits') === waits0 + 1,
        'a pick asked for while the finger is down (no activation) waits');
  fc = waitEvent('Page.fileChooserOpened', 2000);
  await fingerUp();
  chooser = await fc;
  check(!!chooser, "and opens on the finger's up, inside its activation");
  if (chooser) await send('DOM.setFileInputFiles', { files: [PIC_TALL, PIC_WIDE], backendNodeId: chooser.backendNodeId });
  await sleep(500);
  check(await get(9) === 2, 'the pictures picked there are held');

  // The console opened from a row (the Mod menu row): it opens while the
  // finger is down, and the field is focused on its up.
  await arm(3);
  await fingerDown('b-ok');
  await sleep(300);
  check(await get(14) === 1 && !await focused(), 'the console opens from a row while the finger is down');
  await fingerUp();
  await sleep(100);
  check(await focused(), "the text field is focused on the finger's up");
  await fingerDown('b-pause');
  await sleep(80);
  await fingerUp();
  await sleep(300);
  check(await get(14) === 0 && !await focused(), 'PAUSE closes the console and the field lets go');
  if (await get(0) === SCR_PAUSE) { await press('Escape'); await sleep(300); }
  check(await get(0) === SCR.PLAY, 'back in play after');
  await shot('console-touch-closed');
  await viewport(1256, 844, false);
  await evaluate(`document.body.classList.remove('touch'); layout();`);

  const errors = consoleLines.filter((l) => /^(error|exception)/.test(l));
  check(errors.length === 0, `no errors in the console${errors.length ? ': ' + errors.join(' | ') : ''}`);
}

try {
  await main();
} catch (e) {
  check(false, 'test ran to the end: ' + e.message);
} finally {
  try { ws?.close(); } catch {}
  // Wait for the browser to let go of its profile before removing it: on a
  // busy machine 500 ms was not enough (EBUSY on Default\DIPS).
  const gone = new Promise((r) => { if (chrome.exitCode !== null) r(); else chrome.once('exit', r); });
  chrome.kill();
  await Promise.race([gone, sleep(5000)]);
  try { rmSync(PROFILE, { recursive: true, force: true, maxRetries: 10, retryDelay: 200 }); }
  catch (e) { console.log(`note: the test profile stays in dev/ (${e.code})`); }
}
console.log(`VERDICT ${failures ? 'FAIL' : 'PASS'} (${failures} failed)`);
process.exit(failures ? 1 : 0);
