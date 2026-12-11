// The world map in the real web build (dev/web-test/index.html), in headless
// Chromium: M opens it on the player, T refuses until the closest zoom, the
// arrows move it, T at the closest zoom puts the player on the middle cell, S
// turns it, TAB steps the draw distance, M and ESC go back to play.
//
//   node tools/press_map.mjs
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
const PROFILE = join(ROOT, 'dev', 'chrome-map-profile');
const CHROME = findBrowser();
if (!CHROME) { console.log(NO_BROWSER); console.log('VERDICT FAIL'); process.exit(1); }
const PORT_FILE = join(PROFILE, 'DevToolsActivePort');
const SCR = { TITLE: 0, PLAY: 1, PAUSE: 2, CONTROLS: 5, MAP: 12 };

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
  KeyM: { key: 'm', code: 'KeyM', windowsVirtualKeyCode: 77 },
  KeyS: { key: 's', code: 'KeyS', windowsVirtualKeyCode: 83 },
  Equal: { key: '=', code: 'Equal', windowsVirtualKeyCode: 187 },
  Minus: { key: '-', code: 'Minus', windowsVirtualKeyCode: 189 },
  Tab: { key: 'Tab', code: 'Tab', windowsVirtualKeyCode: 9 },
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

  const get = (i) => evaluate(`Module._dw_test_get(${i})`);
  const S = await get(27);
  // The short way round the world from a to b.
  const wrapD = (a, b) => { let d = (b - a) % S; if (d > S / 2) d -= S; if (d < -S / 2) d += S; return d; };
  // Every new game is the same world: the seed is the default, and a second
  // game from the title starts it again in the same place.
  const seed0 = await get(28), sx = await get(22), sy = await get(23);
  check(seed0 === 292, `a new game starts on the default world (seed ${seed0})`);
  await press('Escape', 400);
  for (let i = 0; i < 7; ++i) await press('ArrowDown');
  await press('Enter', 400);
  check(await waitScr(SCR.TITLE), 'Quit to title');
  await press('Enter');
  check(await waitScr(SCR.PLAY), 'a second game starts');
  await sleep(500);
  check(await get(28) === seed0 && await get(22) === sx && await get(23) === sy,
        `the second game is the same world, the same start (${await get(22)}, ${await get(23)})`);
  const px0 = await get(22), py0 = await get(23);

  await press('KeyM', 400);
  check(await scr() === SCR.MAP, 'M opens the world map');
  const mid = Math.floor(S / 2);
  // The farthest zoom shows the whole world and opens on its middle; any
  // closer one (a big world's first opening) opens on the player.
  let zoomMin = 0;
  while (zoomMin < 6 && S * [0.125, 0.25, 0.5, 1, 2, 4, 8][zoomMin] < 160) ++zoomMin;
  if (await get(26) === zoomMin)
    check(await get(24) === mid && await get(25) === mid, `at the farthest zoom the map opens on the world's middle (${mid})`);
  else
    check(await get(24) === px0 && await get(25) === py0, `a ${S} cell world's map opens on the player (${px0}, ${py0})`);
  await shot('map-open');
  await press('Enter', 300);
  check(await get(24) === px0 && await get(25) === py0, `ENTER puts it on the player (${px0}, ${py0})`);
  // The default world's shop: its way in is near the start, and the map
  // marks it (the picture shows the lilac Shop diamond south of the arrow).
  const shx = await get(29), shy = await get(30);
  check(shx >= 0 && shy >= 0 && Math.abs(wrapD(px0, shx)) <= 20 && Math.abs(wrapD(py0, shy)) <= 20,
        `the default world has a shop near the start (${shx}, ${shy})`);
  await shot('map-shop');

  const zoom0 = await get(26);
  const h0 = await hash();
  await press('KeyT', 400);
  check(await scr() === SCR.MAP && await get(22) === px0, 'T below the closest zoom does not teleport');
  check(await hash() !== h0, 'and the map says why');
  await shot('map-zoom-first');

  for (let i = 0; i < 8 && await get(26) < 6; ++i) await press('Equal', 200);
  check(await get(26) === 6, `+ zooms in to the closest step (from ${zoom0})`);
  await press('Minus', 200);
  check(await get(26) === 5, '- zooms back out');
  await press('Equal', 200);

  // A held arrow, toward the side of the world with more room: the map moves
  // that way, the player stays put. The map shows the world once, so its
  // middle stops at the edge.
  const east = px0 < S / 2, arrow = east ? 'ArrowRight' : 'ArrowLeft';
  await keyDown(arrow); await sleep(700); await keyUp(arrow); await sleep(250);
  const tx = await get(24), ty = await get(25);
  const moved = (tx - px0) * (east ? 1 : -1);
  check(moved >= 6 && moved <= 40 && ty === py0, `holding ${arrow} moves the map ${east ? 'east' : 'west'} (${moved} cells)`);
  await keyDown(arrow); await sleep(4500); await keyUp(arrow); await sleep(250);
  const edge = await get(24);
  // A long hold reaches the edge of a small world and stops there; on a big
  // one it is still going the same way, with no jump round the back.
  if (S <= 256) check(edge === (east ? S - 1 : 0), `the map stops at the world's edge (${edge})`);
  else check((edge - tx) * (east ? 1 : -1) > 40 && edge >= 0 && edge < S, `a long hold keeps going the same way (${tx} to ${edge})`);
  // Back to the first target: ENTER on the player, then the same held arrow.
  await press('Enter', 300);
  await keyDown(arrow); await sleep(700); await keyUp(arrow); await sleep(250);
  const tx2 = await get(24);
  check(Math.abs(tx2 - tx) <= 8, `the same hold lands near the same cell (${tx2} against ${tx})`);
  check(await get(22) === px0 && await get(23) === py0, 'the player has not moved yet');
  await shot('map-moved');

  await press('KeyT', 500);
  check(await waitScr(SCR.PLAY, 20), 'T at the closest zoom goes back to play');
  check(await conOpen() === 0, 'and does not open the console');
  const px1 = await get(22), py1 = await get(23);
  const off = Math.max(Math.abs(wrapD(tx2, px1)), Math.abs(wrapD(ty, py1)));
  check(off <= 4, `the player stands at the map's middle (${px1}, ${py1}), target (${tx2}, ${ty})`);
  await sleep(300);
  await shot('map-teleported');

  await press('KeyM', 400);
  check(await scr() === SCR.MAP && await get(24) === px1 && await get(25) === py1,
        'M opens the map again, on the player\'s new cell');
  const h1 = await hash();
  await keyDown('KeyS'); await sleep(400); await keyUp('KeyS'); await sleep(250);
  check(await hash() !== h1, 'holding S turns the map');
  await shot('map-turned');
  const h2 = await hash();
  await press('Tab', 300);
  check(await hash() !== h2, 'TAB steps the draw distance on the map');
  await shot('map-distance');
  await press('Enter', 300);
  check(await get(24) === px1 && await get(25) === py1, 'ENTER puts the map back on the player');
  await press('KeyM', 400);
  check(await scr() === SCR.PLAY, 'M goes back to play');
  await press('KeyM', 400);
  await press('Escape', 400);
  check(await scr() === SCR.PLAY, 'ESC goes back to play');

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
