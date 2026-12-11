// The fight mode in the real web build (dev/web-test/index.html), in headless
// Chromium: the title's last row starts it, the arrows walk, W punches, down
// forward W throws a fire blast, ESC shows the moves and stops the clock, a
// knock-out brings round two, Dexter knocked out ends the run and ENTER starts
// another, ESC goes back to the title.
//
//   node tools/press_fight.mjs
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
const PROFILE = join(ROOT, 'dev', 'chrome-fight-profile');
const CHROME = findBrowser();
if (!CHROME) { console.log(NO_BROWSER); console.log('VERDICT FAIL'); process.exit(1); }
const PORT_FILE = join(PROFILE, 'DevToolsActivePort');
const SCR = { TITLE: 0, PLAY: 1, FIGHT: 13 };
const PH = { INTRO: 0, FIGHT: 1, KO: 2, OVER: 3 };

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
  KeyW: { key: 'w', code: 'KeyW', windowsVirtualKeyCode: 87 },
  KeyA: { key: 'a', code: 'KeyA', windowsVirtualKeyCode: 65 },
};
const keyDown = (k) => send('Input.dispatchKeyEvent', { type: 'keyDown', ...KEYS[k] });
const keyUp = (k) => send('Input.dispatchKeyEvent', { type: 'keyUp', ...KEYS[k] });
async function press(k, settle = 250) { await keyDown(k); await sleep(60); await keyUp(k); await sleep(settle); }

const get = (i) => evaluate(`Module._dw_test_get(${i})`);
const scr = () => get(0);
async function waitScr(s, tries = 50) { for (let i = 0; i < tries && await scr() !== s; ++i) await sleep(100); return await scr() === s; }
async function waitPhase(p, tries = 80) { for (let i = 0; i < tries && await get(31) !== p; ++i) await sleep(100); return await get(31) === p; }
const setHp = (player, foe) => evaluate(`Module._dw_test_fight_hp(${player}, ${foe})`);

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
  check(await waitScr(SCR.TITLE), 'the title is up');
  await shot('fight-title');

  // The last row of the title: up from Play wraps to it.
  await press('ArrowUp');
  await shot('fight-title-row');
  await press('Enter', 400);
  check(await waitScr(SCR.FIGHT), 'Fight mode on the title starts the fight');
  check(await get(31) === PH.INTRO && await get(33) === 1, 'it opens on round 1, with the intro');
  await shot('fight-intro');
  check(await waitPhase(PH.FIGHT), 'the intro gives way to the fight');
  // Plenty of health on both sides, so luck does not end the test early.
  await setHp(100, 500);

  // Walking: right moves him right.
  const x0 = await get(40);
  await keyDown('ArrowRight'); await sleep(400); await keyUp('ArrowRight');
  const x1 = await get(40);
  check(x1 > x0 + 10, `holding right walks him right (${x0} to ${x1})`);

  // A punch: he leaves idle for it.
  await keyDown('KeyW'); await sleep(50);
  const act = await get(37);
  await keyUp('KeyW');
  check(act === 4 || await get(37) === 4, 'W punches');
  await sleep(500);
  await setHp(100, 500);

  // Down, forward, W: a fire blast leaves his hands. A blow can interrupt
  // it, so a few tries are allowed.
  let fired = false;
  for (let i = 0; i < 6 && !fired; ++i) {
    await setHp(100, 500);
    await press('ArrowDown', 30);
    await press('ArrowRight', 30);
    await keyDown('KeyW'); await sleep(60); await keyUp('KeyW');
    for (let k = 0; k < 8 && !fired; ++k) { await sleep(50); fired = await get(39) > 0; if (fired) await shot('fight-fire'); }
    if (!fired) await sleep(500);
  }
  check(fired, 'down, forward, W throws a fire blast');

  // ESC: the moves list, and the clock stops.
  await setHp(100, 500);
  await press('Escape', 400);
  check(await get(36) === 1 && await scr() === SCR.FIGHT, 'ESC shows the moves list');
  const hpA = await get(34), hpB = await get(35), xA = await get(40);
  await sleep(1200);
  check(await get(34) === hpA && await get(35) === hpB && await get(40) === xA, 'and nothing moves while it is up');
  await shot('fight-moves');
  await press('Enter', 400);
  check(await get(36) === 0 && await scr() === SCR.FIGHT, 'ENTER goes back to the fight');

  // The opponent on his last point: walk in and punch until he drops.
  let ko = false;
  for (let i = 0; i < 60 && !ko; ++i) {
    await setHp(100, 1);
    await keyDown('ArrowRight'); await sleep(120); await keyUp('ArrowRight');
    await press('KeyW', 120);
    await press('KeyA', 120);
    ko = await get(32) >= 1;
  }
  check(ko, 'the opponent is knocked out');
  await shot('fight-ko');
  check(await waitPhase(PH.INTRO, 60), 'the next opponent is on the way');
  check(await get(33) === 2 && await get(32) === 1, `round 2, one beaten (${await get(33)}, ${await get(32)})`);
  check(await waitPhase(PH.FIGHT), 'round 2 begins');
  await sleep(800);
  await shot('fight-round2');

  // Round 3 is the pig: it spits piglets. Dexter stands and guards; a piglet
  // shows up in the air within a few seconds.
  await evaluate('Module._dw_test_fight_round(3)');
  check(await waitPhase(PH.FIGHT), 'round 3 begins');
  let piglet = false;
  await keyDown('ArrowLeft');
  for (let i = 0; i < 150 && !piglet; ++i) {
    await setHp(100, 500);
    await sleep(100);
    piglet = await evaluate('Module._dw_test_get(44)') > 0;
    if (piglet) { await sleep(250); await shot('fight-pig'); }
  }
  await keyUp('ArrowLeft');
  check(piglet, 'the pig spits a piglet');
  await evaluate('Module._dw_test_fight_round(2)');
  await waitPhase(PH.FIGHT);

  // Dexter on his last point, standing still: the run ends.
  let over = false;
  for (let i = 0; i < 200 && !over; ++i) { await setHp(1, 0); await sleep(150); over = await get(31) === PH.OVER; }
  check(over, 'knocked out, the run ends');
  await sleep(1500);
  await shot('fight-over');
  check(await get(41) >= 0, 'the best is kept');
  await press('Enter', 500);
  check(await scr() === SCR.FIGHT && await get(33) === 1 && await get(32) === 0 && await get(34) === 100,
        'ENTER starts again from round 1');
  check(await get(41) >= 1, `the best is now at least 1 (${await get(41)})`);

  // ESC twice: the moves, then the title.
  await waitPhase(PH.FIGHT);
  await press('Escape', 400);
  await press('Escape', 400);
  check(await waitScr(SCR.TITLE), 'ESC, ESC goes back to the title');
  // And Play still starts the world.
  await press('Enter', 400);
  check(await waitScr(SCR.PLAY, 100), 'Play still starts the world');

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
