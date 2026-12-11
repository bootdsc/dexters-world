// Saves a game to a file and loads it back, in headless Chromium, the way a
// player does it: the pause card's Save game and Load game rows, the title's
// Load game row, the browser's download and its file picker.
//
//   node web/test_save.mjs
//
// Every step prints PASS or FAIL; the last line is the verdict, and the exit
// code is 1 on any failure. Screenshots go to dev/shots/ (gitignored), the
// files it saves to dev/save-test/. The browser is found as test_web.mjs
// finds it: DW_CHROME (the environment or local.env), else one installed.
import { spawn } from 'node:child_process';
import { mkdirSync, rmSync, writeFileSync, existsSync, readFileSync, readdirSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { findBrowser, NO_BROWSER } from '../tools/local.mjs';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const PAGE = join(ROOT, 'web', 'dist', 'index.html');
const TEST_PAGE = join(ROOT, 'dev', 'web-test', 'index.html');
const SHOTS = join(ROOT, 'dev', 'shots');
const PROFILE = join(ROOT, 'dev', 'chrome-save-profile');
const FILES = join(ROOT, 'dev', 'save-test');
const DOWNLOADS = join(FILES, 'downloads');
const CHROME = findBrowser();
const PORT_FILE = join(PROFILE, 'DevToolsActivePort');

let failures = 0;
const check = (ok, what) => { console.log(`${ok ? 'PASS' : 'FAIL'} ${what}`); if (!ok) ++failures; };
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

if (!existsSync(PAGE) || !existsSync(TEST_PAGE)) { console.log('FAIL no build: run python web/build.py'); console.log('VERDICT FAIL'); process.exit(1); }
if (!CHROME) { console.log(NO_BROWSER); console.log('VERDICT FAIL'); process.exit(1); }
mkdirSync(SHOTS, { recursive: true });
rmSync(PROFILE, { recursive: true, force: true });
rmSync(FILES, { recursive: true, force: true });
mkdirSync(DOWNLOADS, { recursive: true });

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
const waiters = [];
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
const KEYS = {
  Enter: { key: 'Enter', code: 'Enter', windowsVirtualKeyCode: 13 },
  ArrowUp: { key: 'ArrowUp', code: 'ArrowUp', windowsVirtualKeyCode: 38 },
  ArrowLeft: { key: 'ArrowLeft', code: 'ArrowLeft', windowsVirtualKeyCode: 37 },
  ArrowDown: { key: 'ArrowDown', code: 'ArrowDown', windowsVirtualKeyCode: 40 },
  KeyW: { key: 'w', code: 'KeyW', windowsVirtualKeyCode: 87 },
  KeyA: { key: 'a', code: 'KeyA', windowsVirtualKeyCode: 65 },
  Escape: { key: 'Escape', code: 'Escape', windowsVirtualKeyCode: 27 },
};
const keyDown = (k) => send('Input.dispatchKeyEvent', { type: 'keyDown', ...KEYS[k] });
const keyUp = (k) => send('Input.dispatchKeyEvent', { type: 'keyUp', ...KEYS[k] });
// A press, then long enough for the game to have read it and drawn the card.
async function press(k, ms = 60) { await keyDown(k); await sleep(ms); await keyUp(k); await sleep(150); }

// Screens as app_internal.h numbers them, and the save's answers
// (main_web.cpp SaveResult) as the page words them.
const SCR = { TITLE: 0, PLAY: 1, PAUSE: 2, LOADING: 10 };
const SAYS = {
  notSave: "That file is not a Dexter's World save.",
  version: 'That save is from a different version of the game.',
  damaged: 'That save file is damaged.',
};
const get = (what) => evaluate(`Module._dw_test_get(${what})`);
const exec = (line) => evaluate(`(() => { const p = Module.stringToNewUTF8(${JSON.stringify(line)});
  const r = Module.UTF8ToString(Module._dw_exec(p)); Module._free(p); return r; })()`);
// The save text straight from the game, without the download.
const exportText = () => evaluate(`(() => { const p = Module._dw_save_export();
  const t = p ? Module.UTF8ToString(p) : ''; Module._dw_save_done(); return t; })()`);
const noteText = () => evaluate(`(() => { const n = document.getElementById('note');
  return n.classList.contains('on') ? n.textContent : ''; })()`);
const noteOff = () => evaluate(`document.getElementById('note').classList.remove('on')`);
async function waitScr(scr, ms = 30000) {
  for (let t = 0; t < ms; t += 100) { if (await get(0) === scr) return true; await sleep(100); }
  return false;
}
async function waitNote(ms = 5000) {
  for (let t = 0; t < ms; t += 50) { const n = await noteText(); if (n) return n; await sleep(50); }
  return '';
}
async function openPage(page, hook = true) {
  await send('Page.navigate', { url: pathToFileURL(page).href });
  let ready = false;
  const want = hook ? '&& typeof Module._dw_test_get === "function"' : '';
  for (let i = 0; i < 150 && !ready; ++i) {
    await sleep(100);
    ready = await evaluate(`typeof ready !== "undefined" && ready && typeof Module !== "undefined" ${want}`);
  }
  await sleep(1500);                          // past the 1 s boot splash
  return ready;
}
// A file handed to the page's picker: the row is under the cursor already.
async function pickWith(file) {
  const fc = waitEvent('Page.fileChooserOpened', 4000);
  await keyDown('Enter'); await sleep(60); await keyUp('Enter');
  const chooser = await fc;
  if (chooser) await send('DOM.setFileInputFiles', { files: [file], backendNodeId: chooser.backendNodeId });
  return chooser;
}
// The picture as a PNG, and how many pixels of the picture now differ from one
// by more than a step of the panel's 16-bit color. A step is let through
// because the block colors are rebuilt only as the daylight crosses one of 512
// steps (src/render/shade.cpp shadeFor): a game that has been running holds
// the colors of the moment it crossed, a game just loaded those of this
// moment, and the two can sit one color step apart on a few texels. The
// number that differ at all is printed beside it.
const grab = () => evaluate(`document.getElementById('screen').toDataURL('image/png')`);
const differs = (url) => evaluate(`new Promise((res) => { const im = new Image();
  im.onload = () => { const c = document.getElementById('screen');
    const o = document.createElement('canvas'); o.width = c.width; o.height = c.height;
    const x = o.getContext('2d'); x.drawImage(im, 0, 0);
    const a = x.getImageData(0, 0, c.width, c.height).data, b = c.getContext('2d').getImageData(0, 0, c.width, c.height).data;
    let n = 0, far = 0, x0 = c.width, y0 = c.height, x1 = -1, y1 = -1;
    for (let i = 0; i < a.length; i += 4) {
      const dr = Math.abs(a[i] - b[i]), dg = Math.abs(a[i + 1] - b[i + 1]), db = Math.abs(a[i + 2] - b[i + 2]);
      if (!dr && !dg && !db) continue;
      ++n;
      if (dr <= 9 && dg <= 5 && db <= 9) continue;
      const px = (i >> 2) % c.width, py = Math.floor((i >> 2) / c.width);
      ++far; x0 = Math.min(x0, px); y0 = Math.min(y0, py); x1 = Math.max(x1, px); y1 = Math.max(y1, py);
    }
    window.dwDiffBox = far ? [x0, y0, x1, y1] : null;
    window.dwDiffAny = n;
    res(far); };
  im.onerror = () => { window.dwDiffAny = -1; res(-1); };
  im.src = ${JSON.stringify(url)}; })`);
const anyDiff = () => evaluate('window.dwDiffAny');
// The same picture: no pixel more than a color step away. Says both counts.
async function samePicture(url, what, keep) {
  const far = await differs(url), any = await anyDiff();
  check(far === 0, `${what} (${far} pixels differ by more than a color step, ${any} at all)`);
  if (far !== 0 && keep) await keepDiff(keep, url);
}
// Where the last differs() found its pixels, and both pictures kept to look at.
async function keepDiff(name, url) {
  const box = await evaluate('window.dwDiffBox');
  if (!box) return;
  writeFileSync(join(SHOTS, name + '-was.png'), Buffer.from(url.split(',')[1], 'base64'));
  writeFileSync(join(SHOTS, name + '-now.png'), Buffer.from((await grab()).split(',')[1], 'base64'));
  console.log(`MEASURE ${name}: the pixels that differ lie in x ${box[0]} to ${box[2]}, y ${box[1]} to ${box[3]}; both pictures are in dev/shots`);
}
function writeFile(name, data) { const p = join(FILES, name); writeFileSync(p, data); return p; }
function savedFiles() { return readdirSync(DOWNLOADS).filter((f) => f.endsWith('.dwsave')); }
async function waitDownload(had, ms = 8000) {
  for (let t = 0; t < ms; t += 100) {
    const now = savedFiles().filter((f) => !had.includes(f));
    if (now.length) { await sleep(300); return now[0]; }      // let the browser finish writing
    await sleep(100);
  }
  return '';
}
// 24-bit BMP, colorAt(x, y) with y from the top: a picture of the player's.
function bmp(w, h, colorAt) {
  const row = (w * 3 + 3) & ~3, size = 54 + row * h;
  const b = Buffer.alloc(size);
  b.write('BM', 0); b.writeUInt32LE(size, 2); b.writeUInt32LE(54, 10);
  b.writeUInt32LE(40, 14); b.writeInt32LE(w, 18); b.writeInt32LE(h, 22);
  b.writeUInt16LE(1, 26); b.writeUInt16LE(24, 28); b.writeUInt32LE(row * h, 34);
  for (let y = 0; y < h; ++y) for (let x = 0; x < w; ++x) {
    const [r, g, bl] = colorAt(x, h - 1 - y);
    const o = 54 + y * row + x * 3;
    b[o] = bl; b[o + 1] = g; b[o + 2] = r;
  }
  return b;
}
// The sum a save's last line carries (main_web.cpp crcText), and a save's
// lines closed with it: what a changed file needs to get past that check and
// reach the one being tested.
function crc32(s) {
  let c = 0xFFFFFFFF;
  for (let i = 0; i < s.length; ++i) {
    c ^= s.charCodeAt(i);
    for (let k = 0; k < 8; ++k) c = (c >>> 1) ^ (0xEDB88320 & -(c & 1));
  }
  return (~c) >>> 0;
}
const seal = (lines) => lines + 'end=' + crc32(lines.replace(/\r/g, '')).toString(16).padStart(8, '0') + '\n';
// One line of a save, by its key, and the save with that line changed.
const lineOf = (text, key) => text.split('\n').find((l) => l.startsWith(key + '='));
const withLine = (text, key, to) => text.split('\n').map((l) => (l.startsWith(key + '=') ? to(l) : l)).join('\n');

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
    const i = m.method ? waiters.findIndex((w) => w.method === m.method) : -1;
    if (i >= 0) waiters.splice(i, 1)[0].res(m.params);
  });
  await send('Page.enable');
  await send('Runtime.enable');
  await send('Emulation.setDeviceMetricsOverride', { width: 1256, height: 844, deviceScaleFactor: 1, mobile: false });
  await send('Page.setInterceptFileChooserDialog', { enabled: true });
  await send('Page.setDownloadBehavior', { behavior: 'allow', downloadPath: DOWNLOADS });

  // ---- the title: a Load game row, and a file that is not a save ---------------------
  check(await openPage(TEST_PAGE), 'the test page loads');
  check(await get(0) === SCR.TITLE, 'it stands on the title');
  await shot('save-title-1256');
  await evaluate('Module.dwSave.download()');
  check(await noteText() === 'There is no game to save yet.' && savedFiles().length === 0,
        `no run, no save file: "${await noteText()}"`);
  await noteOff();
  const NOT_SAVE = writeFile('notes.txt', 'shopping list\nmilk\n');
  await press('ArrowDown'); await press('ArrowDown');       // Play, Fight mode, Load game
  let chooser = await pickWith(NOT_SAVE);
  check(!!chooser && chooser.mode === 'selectSingle', `the title's Load game row opens a picker for one file (${chooser?.mode})`);
  let said = await waitNote();
  check(said === SAYS.notSave, `a text file is turned away in words: "${said}"`);
  await sleep(300);
  check(await get(0) === SCR.TITLE, 'and the title stays');
  await shot('save-title-refused-1256');
  await noteOff();

  // ---- a run worth saving ---------------------------------------------------------
  await press('ArrowUp'); await press('ArrowUp');
  await press('Enter');
  check(await waitScr(SCR.PLAY), 'ENTER on Play starts a run');
  await sleep(400);
  // DW_SAVE_SEED pins the world, to run a failure again; otherwise it is the
  // one Play rolled, and the seed is printed with the save.
  if (process.env.DW_SAVE_SEED) {
    await exec(`newworld ${process.env.DW_SAVE_SEED} small`);
    await waitScr(SCR.PLAY);
    await sleep(400);
  }
  // Two pictures of his, one hung on a wall.
  const PIC_A = writeFile('pic-a.bmp', bmp(120, 120, (x, y) => (y >= 90 ? [0, 200, 0] : x < 60 ? [255, 0, 0] : [255, 255, 0])));
  const PIC_B = writeFile('pic-b.bmp', bmp(90, 90, () => [0, 200, 200]));
  let fc = waitEvent('Page.fileChooserOpened', 4000);
  await evaluate('Module._dw_test_arm(1)');
  await keyDown('Enter'); await sleep(60); await keyUp('Enter');
  chooser = await fc;
  if (chooser) await send('DOM.setFileInputFiles', { files: [PIC_A, PIC_B], backendNodeId: chooser.backendNodeId });
  for (let i = 0; i < 30 && await get(9) !== 2; ++i) await sleep(100);
  check(await get(9) === 2, `he picks two pictures (${await get(9)} held)`);
  await evaluate('Module._dw_test_wall()');
  await sleep(300);
  const frameSlot = await get(11);
  await evaluate(`Module._dw_tap(62 + 36 * ${frameSlot} + 16, 282 + 16)`);
  await sleep(300);
  await press('KeyA');
  await sleep(400);
  check(await get(10) === 1, `and hangs one (${await get(10)} hung)`);
  // Things of his own on the bar, a changed tunable, the afternoon, some
  // digging and a walk: what a save has to bring back.
  for (const line of ['give torch 40', 'give plank 17', 'set reach 6.5', 'time 15']) {
    const r = await exec(line);
    check(r.startsWith('OK'), `mod menu: ${line} (${r.trim().split('\n').slice(1).join(' / ')})`);
  }
  await keyDown('KeyW'); await sleep(1500); await keyUp('KeyW');
  await keyDown('ArrowLeft'); await sleep(500); await keyUp('ArrowLeft');
  await keyDown('ArrowUp'); await sleep(900); await keyUp('ArrowUp');
  // Settings: the minimap on, from its row, as he would.
  check(await get(19) === 0, 'the minimap starts off');
  await press('Escape');
  check(await get(0) === SCR.PAUSE, 'ESC opens the pause card');
  await shot('save-pause-card-1256');
  for (let i = 0; i < 3; ++i) await press('ArrowDown');     // Resume, Save game, Load game, Settings
  await press('Enter');
  await shot('save-settings-1256');
  for (let i = 0; i < 4; ++i) await press('ArrowDown');     // Sound, Music, Draw distance, Turn speed, Minimap
  await press('Enter');
  check(await get(19) === 1, 'Settings turns the minimap on');
  await press('Escape');                                    // back to the pause card
  await press('Escape');                                    // and to play
  check(await get(0) === SCR.PLAY, 'ESC twice is back in play');
  await sleep(3000);                                        // dust settles: nothing in the air to draw

  // ---- Save game, from its row ------------------------------------------------------
  await press('Escape');
  check(await get(0) === SCR.PAUSE, 'the pause card again');
  const ref = await grab();
  await sleep(1000);
  await differs(ref);
  const drift = await anyDiff();
  check(drift === 0, `the picture behind the card stands still (${drift} pixels differ a second apart)`);
  const direct = await exportText();
  await press('ArrowDown');                                 // Save game
  const had = savedFiles();
  await keyDown('Enter'); await sleep(60); await keyUp('Enter');
  const name = await waitDownload(had);
  check(/^dexters-world-\d{4}-\d\d-\d\d-\d{6}\.dwsave$/.test(name), `Save game hands over a file named by the day and time (${name || 'none'})`);
  said = await waitNote();
  check(said === 'Game saved. Look in your downloads for ' + name, `and says so: "${said}"`);
  await shot('save-saved-note-1256');
  check(await get(0) === SCR.PAUSE, 'the pause card stays up after the save');
  if (!name) throw new Error('no save file came down: nothing to load');
  const SAVE = join(DOWNLOADS, name);
  const bytes = readFileSync(SAVE);
  const text = bytes.toString('utf8');
  console.log(`MEASURE the save file: ${bytes.length.toLocaleString('en-US')} bytes, ${text.split('\n').length - 1} lines`);
  check(text.startsWith('DWSAVE1\n') && /\nend=[0-9a-f]{8}\n$/.test(text), 'the file opens with DWSAVE1 and closes with end and a sum');
  const lines = text.replace(/end=[0-9a-f]{8}\n$/, '');
  check(seal(lines) === text, 'the sum on the last line is the sum of the whole file');
  check(text === direct, 'the file is what the game wrote, byte for byte');
  check(!/[^\x20-\x7e\n]/.test(text), 'the file is plain text: it survives a mail or a chat');
  check(text.split('\n').filter((l) => l.startsWith('pic=')).length === 2 && !!lineOf(text, 'pics'), 'his two pictures are in the file');
  const tuneLine = text.split('\n').find((l) => l.startsWith('tune=reach:'));
  check(tuneLine === 'tune=reach:40d00000', `the changed tunable is in the file (${tuneLine})`);
  check(lineOf(text, 'set')?.split(',')[2] === '1', `the minimap setting is in the file (${lineOf(text, 'set')})`);
  const seed = lineOf(text, 'seed');
  const was = { points: await get(1), held: await get(2), sel: await get(8), phase: await get(20), frames: await get(10), size: await get(18) };
  console.log(`MEASURE saved run: ${seed}, ${JSON.stringify(was)}`);
  const again = await exportText();
  check(again === text, 'the world stands still behind the card: a second save is the same');

  // ---- Load game on a fresh page, from the title --------------------------------------
  check(await openPage(TEST_PAGE), 'a fresh page: nothing kept from the visit before');
  check(await get(0) === SCR.TITLE && await get(9) === 0 && await get(19) === 0, 'the title, no pictures, minimap off');
  await press('ArrowDown'); await press('ArrowDown');
  chooser = await pickWith(SAVE);
  check(!!chooser, "the title's Load game row opens the picker");
  check(await waitScr(SCR.LOADING, 3000) || await get(0) === SCR.PAUSE, 'the save is taken: the loading screen');
  check(await waitScr(SCR.PAUSE), 'and it lands on the pause card, as it was saved');
  said = await waitNote(2000);
  check(said === 'Game loaded: ' + name, `the page says so: "${said}"`);
  await sleep(500);
  const back = { points: await get(1), held: await get(2), sel: await get(8), phase: await get(20), frames: await get(10), size: await get(18) };
  check(JSON.stringify(back) === JSON.stringify(was), `points, hand, bar slot, time of day, frames and size are back (${JSON.stringify(back)})`);
  check(await get(9) === 2, `his pictures are back (${await get(9)})`);
  check(await get(19) === 1, 'the minimap is on again');
  const tune = await exec('get reach');
  check(/6\.5/.test(tune), `the tunable is back (${tune.trim().split('\n').slice(1).join(' ')})`);
  const round = await exportText();
  check(round === text, 'saved again at once it is the same file, byte for byte');
  await samePicture(ref, 'the picture behind the card is the one he left', 'save-diff-title-load');
  await shot('save-loaded-1256');
  await noteOff();
  await press('Enter');                                     // Resume
  check(await get(0) === SCR.PLAY, 'Resume goes on playing');
  await sleep(400);
  await shot('save-loaded-play-1256');
  const p0 = await grab();
  await keyDown('ArrowUp'); await keyDown('ArrowLeft'); await sleep(800); await keyUp('ArrowUp'); await keyUp('ArrowLeft');
  check(await differs(p0) > 500, 'and he walks and turns in the loaded world');
  check(await get(10) === 1, 'the frame still hangs after a second of play');

  // ---- Load game over another run, from the pause card --------------------------------
  let r = await exec('newworld 777 medium');
  check(r.startsWith('OK'), 'mod menu: newworld 777 medium');
  check(await waitScr(SCR.PLAY, 60000) && await get(18) === 1, `a Medium world, another run (${await get(18)})`);
  await sleep(400);
  await press('Escape');
  await press('ArrowDown'); await press('ArrowDown');       // Load game
  chooser = await pickWith(SAVE);
  check(!!chooser && chooser.mode === 'selectSingle', "the pause card's Load game row opens the picker");
  await waitScr(SCR.LOADING, 3000);
  check(await waitScr(SCR.PAUSE, 60000), 'the save is loaded over the other run');
  await sleep(500);
  check(await get(18) === 3, `the world is the Globe again, as saved (${await get(18)})`);
  check(await exportText() === text, 'and saved again it is the same file');
  await samePicture(ref, 'with the same picture behind the card', 'save-diff-pause-load');
  await noteOff();

  // ---- files that are not a good save: turned away, the run untouched ------------------
  const stateLine = lineOf(text, 'state'), worldLine = lineOf(text, 'world');
  const flip = (l) => { const i = l.length - 40; return l.slice(0, i) + (l[i] === 'A' ? 'B' : 'A') + l.slice(i + 1); };
  const bad = [
    ['an empty file', '', SAYS.notSave],
    ['a picture', bmp(8, 8, () => [9, 9, 9]), SAYS.notSave],
    ['a live snapshot, not a save', text.replace('DWSAVE1', 'DWLIVE1'), SAYS.notSave],
    ['a save cut in half', text.slice(0, text.length >> 1), SAYS.damaged],
    ['a save without its last line', lines, SAYS.damaged],
    // Changed in the file as it stands: the sum on the last line catches it.
    ['a save with one digit of the seed changed', text.replace(seed, seed.slice(0, -1) + (seed.endsWith('1') ? '2' : '1')), SAYS.damaged],
    ['a save with a setting changed', withLine(text, 'set', (l) => l.replace(/^set=\d/, 'set=7')), SAYS.damaged],
    ['a save with one letter of the world changed', withLine(text, 'world', flip), SAYS.damaged],
    ['a save with two lines swapped', text.replace(stateLine + '\n' + worldLine + '\n', worldLine + '\n' + stateLine + '\n'), SAYS.damaged],
    // Changed and summed again: each item's own check has to catch these.
    ['a save with one letter of the world changed, summed again', seal(withLine(lines, 'world', flip)), SAYS.damaged],
    ['a save with one letter of the player changed, summed again', seal(withLine(lines, 'state', flip)), SAYS.damaged],
    ['a save with one letter of a picture changed, summed again', seal(lines.replace(/\npic=[^\n]+/, (l) => flip(l))), SAYS.damaged],
    ['a save with a picture missing', seal(lines.replace(/\npic=[^\n]+/, '')), SAYS.damaged],
    ['a save without its world', seal(lines.replace(worldLine + '\n', '')), SAYS.damaged],
    ['a save without its player', seal(lines.replace(stateLine + '\n', '')), SAYS.damaged],
    ['a save without its seed', seal(lines.replace(seed + '\n', '')), SAYS.damaged],
    ['a save with its world twice', seal(lines.replace(worldLine + '\n', worldLine + '\n' + worldLine + '\n')), SAYS.damaged],
    ['a save with words after the end', text + 'more\n', SAYS.damaged],
    ['a save with a world size there is not', seal(withLine(lines, 'size', () => 'size=9')), SAYS.version],
    ['a save from a later version', seal(withLine(lines, 'version', () => 'version=2')), SAYS.version],
    ['a save from a later version with lines this one cannot read', withLine(lines, 'version', () => 'version=2').replace(/\nset=[^\n]+/, '\nset=1,2,3,4,5,6,7,8') + 'end=later\n', SAYS.version],
    ['a save whose player is another size', seal(withLine(lines, 'state', (l) => l.replace(/^state=(\d+):/, (m, n) => `state=${+n + 8}:`))), SAYS.version],
    ['a file far too big to be a save', Buffer.concat([Buffer.from('DWSAVE1\n'), Buffer.alloc(40 << 20, 0x41)]), SAYS.notSave],
  ];
  let n = 0;
  // The load left a new pause card, its cursor on Resume: down to Load game,
  // where it stays, since a file turned away leaves the card as it was.
  await press('ArrowDown'); await press('ArrowDown');
  for (const [what, data, want] of bad) {
    const f = writeFile(`bad-${++n}.dwsave`, data);
    await noteOff();
    chooser = await pickWith(f);
    if (!chooser) check(false, `${what}: the picker opened`);
    said = await waitNote();
    const refused = said === want;
    await sleep(250);
    const still = await get(0) === SCR.PAUSE && await exportText() === text;
    check(refused && still, `${what} is turned away and the game goes on untouched: "${said}"`);
    rmSync(f, { force: true });
  }
  await shot('save-damaged-note-1256');
  await noteOff();

  // ---- files that are a good save after a rough trip ----------------------------------
  const good = [
    ['Windows line ends', text.replace(/\n/g, '\r\n')],
    ["an editor's mark at the front", String.fromCharCode(0xFEFF) + text],
    ['blank lines after the end', text + '\n\n'],
    ['a line this version does not know', seal(lines + 'later=thing\n')],
    ['no settings line', seal(lines.replace(lineOf(text, 'set') + '\n', ''))],
  ];
  n = 0;
  for (const [what, data] of good) {
    const f = writeFile(`good-${++n}.dwsave`, data);
    r = await exec('newworld 4242 small');                 // another run first, to load over
    await waitScr(SCR.PLAY, 60000);
    await sleep(300);
    check(await exportText() !== text, `${what}: another run is going`);
    await press('Escape');
    await noteOff();
    await press('ArrowDown'); await press('ArrowDown');     // Load game
    chooser = await pickWith(f);
    await waitScr(SCR.LOADING, 3000);
    const ok = await waitScr(SCR.PAUSE, 60000);
    await sleep(500);
    check(ok && await exportText() === text, `a save with ${what} loads to the same game`);
  }
  await noteOff();

  // ---- every world size ------------------------------------------------------------
  for (const [size, id] of [['medium', 1], ['large', 2], ['globe', 3]]) {
    r = await exec(`newworld ${1000 + id} ${size}`);
    check(r.startsWith('OK') && await waitScr(SCR.PLAY, 120000) && await get(18) === id, `a ${size} world is made`);
    await sleep(400);
    for (const line of ['give plank 30', 'time 9']) await exec(line);
    // A long walk, so a big world's window has moved, with digging on the way.
    await keyDown('ArrowUp'); await sleep(4000); await keyUp('ArrowUp');
    await keyDown('KeyW'); await sleep(1500); await keyUp('KeyW');
    await keyDown('ArrowLeft'); await sleep(400); await keyUp('ArrowLeft');
    await keyDown('ArrowUp'); await sleep(2500); await keyUp('ArrowUp');
    await sleep(3000);
    await press('Escape');
    const pic = await grab();
    const t1 = await exportText();
    const f = writeFile(`world-${size}.dwsave`, t1);
    r = await exec('newworld 5 small');                    // away to another world
    await waitScr(SCR.PLAY, 60000);
    await sleep(300);
    await press('Escape');
    await press('ArrowDown'); await press('ArrowDown');     // Load game
    chooser = await pickWith(f);
    await waitScr(SCR.LOADING, 3000);
    const ok = await waitScr(SCR.PAUSE, 120000);
    await sleep(500);
    const t2 = await exportText();
    check(ok && await get(18) === id, `the ${size} save loads at its size`);
    check(t2 === t1, `the ${size} world saved again is the same file (${t1.length.toLocaleString('en-US')} bytes)`);
    await samePicture(pic, `the ${size} world looks as he left it`, `save-diff-${size}`);
    await shot(`save-loaded-${size}-1256`);
    await press('Enter');                                   // Resume
    await keyDown('ArrowUp'); await sleep(1500); await keyUp('ArrowUp');
    check(await get(0) === SCR.PLAY, `and play goes on in the ${size} world`);
    await noteOff();
  }

  // ---- the page a player gets (web/dist), keys only ------------------------------------
  const ready = await openPage(PAGE, false);
  check(ready && await evaluate('typeof Module._dw_test_get') === 'undefined', 'the public page loads, without the test hooks');
  await press('ArrowDown'); await press('ArrowDown');
  chooser = await pickWith(SAVE);
  check(!!chooser, 'public page: Load game on the title opens the picker');
  said = await waitNote(8000);
  check(said === 'Game loaded: ' + name, `public page: "${said}"`);
  await sleep(4000);                                        // loading, then the pause card
  const got = await exportText();
  check(got === text, 'public page: the loaded game saved again is the same file');
  await samePicture(ref, 'public page: the same picture behind the card', 'save-diff-public');
  await shot('save-public-loaded-1256');
  await noteOff();
  await press('ArrowDown');                                 // Save game
  const had2 = savedFiles();
  await keyDown('Enter'); await sleep(60); await keyUp('Enter');
  const name2 = await waitDownload(had2);
  check(!!name2 && readFileSync(join(DOWNLOADS, name2), 'utf8') === text, `public page: Save game downloads the same game (${name2 || 'none'})`);
  await press('ArrowUp');
  await press('Enter');                                     // Resume
  const q0 = await grab();
  await keyDown('ArrowUp'); await keyDown('ArrowLeft'); await sleep(800); await keyUp('ArrowUp'); await keyUp('ArrowLeft');
  check(await differs(q0) > 500, 'public page: play goes on');

  // ---- the same rows by touch, an iPad on its side ------------------------------------
  // A tap is not a key: the browser lets a download or a picker start only
  // from a press it counts as the player's own, which for a finger is the
  // lift, after the game has read the touch (shell.html files.pick).
  await send('Emulation.setDeviceMetricsOverride', { width: 1180, height: 820, deviceScaleFactor: 1, mobile: true });
  await send('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 });
  await evaluate(`document.body.classList.add('touch'); layout();`);
  await sleep(600);
  const centre = (id) => evaluate(`(() => { const r = document.getElementById('${id}').getBoundingClientRect(); return [r.x + r.width / 2, r.y + r.height / 2]; })()`);
  async function tap(id) {
    const [x, y] = await centre(id);
    await send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints: [{ x, y }] });
    await sleep(80);
    await send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
    await sleep(250);
  }
  await sleep(6000);                                        // no press of his still counts: a cold tap
  await tap('b-pause');
  await sleep(300);
  const touchText = await exportText();
  check(touchText.startsWith('DWSAVE1\n') && touchText !== text, 'touch: PAUSE opens the card on the game as it now stands');
  await tap('b-down');                                      // Save game
  await noteOff();
  const had3 = savedFiles();
  await tap('b-ok');
  const name3 = await waitDownload(had3);
  check(!!name3 && readFileSync(join(DOWNLOADS, name3), 'utf8') === touchText, `touch: OK on Save game downloads the game (${name3 || 'none'})`);
  said = await waitNote(2000);
  check(said.startsWith('Game saved.'), `touch: and the page says so: "${said}"`);
  await shot('save-touch-saved-ipad');
  await noteOff();
  await sleep(6000);                                        // cold again
  await tap('b-down');                                      // Load game
  fc = waitEvent('Page.fileChooserOpened', 4000);
  await tap('b-ok');
  chooser = await fc;
  check(!!chooser && chooser.mode === 'selectSingle', 'touch: OK on Load game opens the picker');
  if (chooser) await send('DOM.setFileInputFiles', { files: [SAVE], backendNodeId: chooser.backendNodeId });
  said = await waitNote(8000);
  check(said === 'Game loaded: ' + name, `touch: "${said}"`);
  await sleep(4000);                                        // loading, then the pause card
  check(await exportText() === text, 'touch: the first save is loaded, the same file when saved again');
  await shot('save-touch-loaded-ipad');
  await tap('b-ok');                                        // Resume
  const w0 = await grab();
  const [ux, uy] = await centre('b-up');
  await send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints: [{ x: ux, y: uy }] });
  await sleep(900);
  await send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
  check(await differs(w0) > 500, 'touch: Resume, and the forward button walks');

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
