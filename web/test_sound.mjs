// Records what web/dist/index.html plays, in headless Chromium, and checks
// that no note clicks.
//
//   node web/test_sound.mjs            the build in web/dist
//   node web/test_sound.mjs <address>  the same checks on a served page
//
// A click is a step in the sound: one sample far from the one before it, the
// way a note is heard when it starts or stops at full level. The test listens
// at the page's own master volume, before the sound card, so it hears what the
// page asks for and not what one machine's speakers make of it.
//
// Every step prints PASS or FAIL; the last line is the verdict, and the exit
// code is 1 on any failure. The recordings go to dev/sound/ (gitignored) as
// WAV files, for an ear to judge:
//   music.wav   the day tune, as a run plays it
//   notes.wav   the tune's first notes and a note cut short, by themselves
import { spawn } from 'node:child_process';
import { createServer } from 'node:http';
import { mkdirSync, rmSync, writeFileSync, existsSync, readFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { findBrowser, NO_BROWSER } from '../tools/local.mjs';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const PAGE = join(ROOT, 'web', 'dist', 'index.html');
// The build is served from this machine for the test, not opened as a file:
// a page opened as a file may not load the recorder's code.
let server = null;
async function address() {
  if (process.argv[2]) return process.argv[2];
  server = createServer((req, res) => {
    res.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8', 'Cache-Control': 'no-store' });
    res.end(readFileSync(PAGE));
  });
  await new Promise((r) => server.listen(0, '127.0.0.1', r));
  return `http://127.0.0.1:${server.address().port}/`;
}
const OUT = join(ROOT, 'dev', 'sound');
const PROFILE = join(ROOT, 'dev', 'chrome-sound-profile');
const CHROME = findBrowser();
if (!CHROME) { console.log(NO_BROWSER); console.log('VERDICT FAIL'); process.exit(1); }
const PORT_FILE = join(PROFILE, 'DevToolsActivePort');

let failures = 0;
const check = (ok, what) => { console.log(`${ok ? 'PASS' : 'FAIL'} ${what}`); if (!ok) ++failures; };
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

if (!process.argv[2] && !existsSync(PAGE)) { console.log('FAIL no build: run python web/build.py'); console.log('VERDICT FAIL'); process.exit(1); }
mkdirSync(OUT, { recursive: true });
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
const KEYS = { Enter: { key: 'Enter', code: 'Enter', windowsVirtualKeyCode: 13 } };
const keyDown = (k) => send('Input.dispatchKeyEvent', { type: 'keyDown', ...KEYS[k] });
const keyUp = (k) => send('Input.dispatchKeyEvent', { type: 'keyUp', ...KEYS[k] });
async function press(k, ms = 60) { await keyDown(k); await sleep(ms); await keyUp(k); }

// The page's side. A recorder on the master volume, and a list of what the
// game asked the page to play while it ran: [seconds, channel, hz, ms, wave].
// The recorder runs on the sound thread (an AudioWorklet), so a busy page
// cannot make it miss a block: a recorder on the page's own thread did, and a
// missed block reads as a click that was never played. Each block comes with
// the frame it started at, and the test fails if the frames from the first
// block to the last are not all there. (The stamps themselves stutter: Chromium
// gives two blocks in a row the same frame and the next one a frame late, so
// they are added up, not compared one by one.) With nothing sounding the
// thread hands the recorder no samples at all; that is silence. The first
// 50 ms are left out: the recorder runs once before it is plugged in.
const RECORD_ON = `(async () => {
  const ac = audio.ac;
  if (!window.__recReady) {
    const src = 'registerProcessor("dw-rec", class extends AudioWorkletProcessor {' +
      ' process(inputs) { const c = inputs[0][0]; this.port.postMessage({ f: currentFrame, c: c ? new Float32Array(c) : new Float32Array(128) }); return true; } });';
    await ac.audioWorklet.addModule(URL.createObjectURL(new Blob([src], { type: 'application/javascript' })));
    window.__recReady = true;
  }
  const sp = new AudioWorkletNode(ac, 'dw-rec', { numberOfInputs: 1, numberOfOutputs: 1, channelCount: 1, channelCountMode: 'explicit' });
  const rec = window.__rec = { sp, chunks: [], t0: -1, first: -1, last: -1, from: Infinity, cut: Infinity, calls: [], voice: audio.voice, sample: audio.sample };
  sp.port.onmessage = (e) => {
    if (e.data.f < rec.from || e.data.f >= rec.cut) return;
    if (rec.first < 0) { rec.first = e.data.f; rec.t0 = e.data.f / ac.sampleRate; }
    rec.last = Math.max(rec.last, e.data.f + e.data.c.length);
    rec.chunks.push(e.data.c);
  };
  audio.master.connect(sp); sp.connect(ac.destination);
  rec.from = Math.ceil((ac.currentTime + 0.05) * ac.sampleRate);
  audio.voice = function (ch, hz, ms, wave, vol) { rec.calls.push([ac.currentTime, ch, hz, ms, wave]); return rec.voice.apply(this, arguments); };
  audio.sample = function (ch, ptr, pcm, rate, vol) { rec.calls.push([ac.currentTime, ch, 0, Math.round(1000 * pcm.length / rate), -1]); return rec.sample.apply(this, arguments); };
  return ac.sampleRate; })()`;
const RECORD_OFF = `(async () => {
  const rec = window.__rec, ac = audio.ac;
  rec.cut = Math.floor(ac.currentTime * ac.sampleRate);  // what comes after is the unplugging, not the game
  audio.master.disconnect(rec.sp); rec.sp.disconnect();
  audio.voice = rec.voice; audio.sample = rec.sample;
  await new Promise((r) => setTimeout(r, 200));        // the last blocks, still on their way
  rec.sp.port.onmessage = null;
  let n = 0; for (const c of rec.chunks) n += c.length;
  const pcm = new Int16Array(n); let o = 0;
  for (const c of rec.chunks) for (let i = 0; i < c.length; ++i) pcm[o++] = Math.max(-32768, Math.min(32767, Math.round(c[i] * 32767)));
  const b = new Uint8Array(pcm.buffer); let s = '';
  for (let i = 0; i < b.length; i += 32768) s += String.fromCharCode.apply(null, b.subarray(i, i + 32768));
  return { b64: btoa(s), t0: rec.t0, calls: rec.calls, rate: ac.sampleRate, lost: rec.last - rec.first - n }; })()`;

function wavFile(pcm, rate) {
  const b = Buffer.alloc(44 + pcm.length * 2);
  b.write('RIFF', 0); b.writeUInt32LE(36 + pcm.length * 2, 4); b.write('WAVE', 8);
  b.write('fmt ', 12); b.writeUInt32LE(16, 16); b.writeUInt16LE(1, 20); b.writeUInt16LE(1, 22);
  b.writeUInt32LE(rate, 24); b.writeUInt32LE(rate * 2, 28); b.writeUInt16LE(2, 32); b.writeUInt16LE(16, 34);
  b.write('data', 36); b.writeUInt32LE(pcm.length * 2, 40);
  for (let i = 0; i < pcm.length; ++i) b.writeInt16LE(pcm[i], 44 + i * 2);
  return b;
}
async function recorded(name) {
  const r = await evaluate(RECORD_OFF);
  const raw = Buffer.from(r.b64, 'base64');
  const pcm = new Int16Array(raw.buffer, raw.byteOffset, raw.length / 2);
  writeFileSync(join(OUT, name + '.wav'), wavFile(pcm, r.rate));
  check(r.lost === 0, `${name}.wav: the recorder missed nothing (${r.lost} samples of ${pcm.length})`);
  return { pcm, rate: r.rate, t0: r.t0, calls: r.calls };
}

// The tune is two triangle waves below 450 Hz at a tenth of full level: from
// one sample to the next they move 0.005 of full level at the very most. A
// step five times that is no part of a note. Sounds other than the tune
// (noise bursts and square waves, which are steps by design) are left out,
// with a margin for where the recorder's blocks fall.
const MUSIC_CH = 4;                    // sfx.cpp: the tune's channels are 4 and 5
function clicks(r, onlyMusic) {
  const limit = 0.025 * 48000 / r.rate * 32767;
  const skip = [];
  if (onlyMusic) for (const [t, ch, , ms] of r.calls) if (ch < MUSIC_CH) skip.push([(t - r.t0 - 0.2) * r.rate, (t - r.t0 + ms / 1000 + 0.2) * r.rate]);
  const at = [];
  let peak = 0, sum = 0, worst = 0;
  for (let i = 1; i < r.pcm.length; ++i) {
    const a = Math.abs(r.pcm[i]); if (a > peak) peak = a;
    sum += r.pcm[i] * r.pcm[i];
    const d = Math.abs(r.pcm[i] - r.pcm[i - 1]);
    if (d <= limit) continue;
    if (skip.some(([a0, a1]) => i >= a0 && i <= a1)) continue;
    if (d > worst) worst = d;
    if (!at.length || i - at[at.length - 1] > r.rate * 0.02) at.push(i);
  }
  return { n: at.length, at: at.map((i) => (i / r.rate).toFixed(3)), worst: worst / 32767,
           peak: peak / 32767, rms: Math.sqrt(sum / r.pcm.length) / 32767 };
}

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
    } else if (m.method === 'Runtime.exceptionThrown') {
      consoleLines.push(`exception: ${m.params.exceptionDetails.exception?.description || m.params.exceptionDetails.text}`);
    }
  });
  await send('Page.enable');
  await send('Runtime.enable');
  await send('Emulation.setDeviceMetricsOverride', { width: 1256, height: 844, deviceScaleFactor: 1, mobile: false });

  const url = await address();
  console.log('page: ' + (server ? PAGE + ', served at ' + url : url));
  await send('Page.navigate', { url });
  let ready = false;
  for (let i = 0; i < 150 && !ready; ++i) { await sleep(100); ready = await evaluate('typeof ready !== "undefined" && ready'); }
  check(ready, 'the page loads and the game starts');
  await sleep(1500);                          // past the 1 s boot splash
  await press('Enter');                       // Play; the press is also what lets the page make sound
  await sleep(4000);                          // loading, then the morning of day one
  check(await evaluate('!!audio.ac && audio.ac.state === "running"'), 'the page has its sound running after the first key');

  // ---- the day tune, as a run plays it -------------------------------------------
  const rate = await evaluate(RECORD_ON);
  await sleep(16000);
  const run = await recorded('music');
  const notes = run.calls.filter((c) => c[1] >= MUSIC_CH).length;
  const others = run.calls.length - notes;
  const a = clicks(run, true);
  check(notes >= 12, `the day tune plays: ${notes} notes in 16 s (and ${others} other sounds), at ${rate} Hz`);
  check(a.rms > 0.005 && a.peak < 0.99, `it is heard and is not clipped (level ${a.rms.toFixed(3)}, peak ${a.peak.toFixed(3)})`);
  check(a.n === 0, `no note of the tune clicks (${a.n} clicks${a.n ? ', the worst a step of ' + a.worst.toFixed(3) + ' of full level, at ' + a.at.slice(0, 8).join(' ') + ' s' : ''})`);

  // ---- the same notes by themselves, and a note cut short ---------------------------
  // The game is taken off the page's sound for this, so nothing else is heard.
  await evaluate(`(() => { window.__dw = Module.dwAudio; Module.dwAudio = { tables() {}, voice() {}, sample() {}, silence() {} }; audio.silence(); })()`);
  await sleep(300);
  await evaluate(RECORD_ON);
  await evaluate(`new Promise((res) => {
    // Bar one of both voices (sfx.cpp), then a long note that the next one
    // takes the channel from after 300 ms, then silence() in the middle of a note.
    const plan = [[0, 4, 262, 1000, 38], [0, 5, 175, 2000, 30], [1000, 4, 294, 500, 38], [1500, 4, 262, 500, 38],
                  [2200, 4, 220, 1000, 38], [2500, 4, 196, 1000, 38], [3700, 5, 175, 1000, 30]];
    for (const [at, ch, hz, ms, vol] of plan) setTimeout(() => audio.voice(ch, hz, ms, 2, vol), at);
    setTimeout(() => audio.silence(), 4000);
    setTimeout(res, 4600);
  })`);
  const alone = await recorded('notes');
  const b = clicks(alone, false);
  check(b.rms > 0.005, `the notes by themselves are heard (level ${b.rms.toFixed(3)})`);
  check(b.n === 0, `no click where a note starts, ends, is cut short or is silenced (${b.n} clicks${b.n ? ', the worst a step of ' + b.worst.toFixed(3) + ' of full level, at ' + b.at.slice(0, 12).join(' ') + ' s' : ''})`);
  // The last 400 ms come after silence(): nothing may be left sounding.
  let tail = 0;
  for (let i = Math.max(0, alone.pcm.length - Math.round(alone.rate * 0.4)); i < alone.pcm.length; ++i) tail = Math.max(tail, Math.abs(alone.pcm[i]));
  check(tail === 0, `silence() leaves nothing sounding (${tail})`);

  // ---- the same notes, asked for late ---------------------------------------------------
  // The sound thread runs ahead in bursts, and a burst can fall between the
  // page reading the clock and the note being written down. The page's clock
  // is set 12 ms slow here, which is that case every time instead of once in
  // a hundred notes: a note timed from the clock alone starts with its fade
  // in already over, at full level.
  await evaluate(`(() => {
    const real = Object.getOwnPropertyDescriptor(BaseAudioContext.prototype, 'currentTime').get;
    Object.defineProperty(audio.ac, 'currentTime', { configurable: true, get() { return real.call(this) - 0.012; } });
  })()`);
  await evaluate(RECORD_ON);
  await evaluate(`new Promise((res) => {
    const plan = [[0, 4, 262, 1000, 38], [0, 5, 175, 2000, 30], [1000, 4, 294, 500, 38], [1500, 4, 262, 500, 38],
                  [2200, 4, 220, 1000, 38], [2500, 4, 196, 1000, 38], [3700, 5, 175, 1000, 30]];
    for (const [at, ch, hz, ms, vol] of plan) setTimeout(() => audio.voice(ch, hz, ms, 2, vol), at);
    setTimeout(() => audio.silence(), 4000);
    setTimeout(res, 4600);
  })`);
  const late = await recorded('late');
  await evaluate(`(() => { delete audio.ac.currentTime; })()`);
  const c = clicks(late, false);
  check(c.rms > 0.005, `the late notes are heard (level ${c.rms.toFixed(3)})`);
  check(c.n === 0, `no click when a note is asked for 12 ms late (${c.n} clicks${c.n ? ', the worst a step of ' + c.worst.toFixed(3) + ' of full level, at ' + c.at.slice(0, 12).join(' ') + ' s' : ''})`);
  await evaluate(`(() => { Module.dwAudio = window.__dw; })()`);

  check(consoleLines.length === 0, `no errors on the page${consoleLines.length ? ': ' + consoleLines.slice(0, 3).join(' | ') : ''}`);
  console.log('recordings: ' + join(OUT, 'music.wav') + ' and ' + join(OUT, 'notes.wav'));
}

main().catch((e) => { console.log('FAIL ' + (e && e.message || e)); ++failures; })
  .finally(async () => {
    try { ws && ws.close(); } catch {}
    try { server && server.close(); } catch {}
    chrome.kill();
    await sleep(300);
    console.log(`VERDICT ${failures ? 'FAIL' : 'PASS'} (${failures} failed)`);
    process.exit(failures ? 1 : 0);
  });
