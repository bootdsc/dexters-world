// This machine's own settings, for the Node scripts.
//
// Where the browser and the scratch folder are differs from one machine to the
// next, so no script names a path of its own. Each asks here:
//
//   local('DW_CACHE')    the value, or '' when it is not set
//   findBrowser()        the Chrome or Chromium to drive, or '' when none is found
//   tempEnv(extra)       the environment with TMP and TEMP under DW_CACHE, when set
//
// A value comes from the environment first, then from local.env at the project
// root (KEY=VALUE lines, # for a comment; local.env.example lists the keys).
// local.env is gitignored: it describes one machine. tools/localenv.py is the
// same thing for the Python tools.
import { existsSync, mkdirSync, readFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { spawnSync } from 'node:child_process';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const FILE = join(ROOT, 'local.env');

let values = null;
function read() {
  if (values) return values;
  values = {};
  if (existsSync(FILE)) {
    for (const raw of readFileSync(FILE, 'utf8').replace(/^\uFEFF/, '').split(/\r?\n/)) {
      const line = raw.trim();
      const at = line.indexOf('=');
      if (!line || line.startsWith('#') || at < 0) continue;
      values[line.slice(0, at).trim()] = line.slice(at + 1).trim();
    }
  }
  return values;
}

export function local(key, fallback = '') {
  return process.env[key] || read()[key] || fallback;
}

// DW_CHROME, else a Chrome, Chromium or Edge where they usually install.
export function findBrowser() {
  const named = local('DW_CHROME');
  if (named) return existsSync(named) ? named : '';
  const places = [];
  for (const v of ['PROGRAMFILES', 'PROGRAMFILES(X86)', 'LOCALAPPDATA']) {
    const base = process.env[v];
    if (!base) continue;
    places.push(join(base, 'Google', 'Chrome', 'Application', 'chrome.exe'),
                join(base, 'Chromium', 'Application', 'chrome.exe'),
                join(base, 'Microsoft', 'Edge', 'Application', 'msedge.exe'));
  }
  places.push('/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
              '/Applications/Chromium.app/Contents/MacOS/Chromium');
  for (const p of places) if (existsSync(p)) return p;
  if (process.platform !== 'win32') {
    for (const name of ['google-chrome', 'chromium', 'chromium-browser', 'chrome']) {
      const r = spawnSync('which', [name], { encoding: 'utf8' });
      if (r.status === 0 && r.stdout.trim()) return r.stdout.trim();
    }
  }
  return '';
}

// What to print when findBrowser() comes back empty.
export const NO_BROWSER = 'FAIL no browser: set DW_CHROME (the environment or local.env) to a Chrome or Chromium';

export function tempEnv(extra = {}) {
  const env = { ...process.env, ...extra };
  const cache = local('DW_CACHE');
  if (cache) {
    const tmp = join(cache, 'tmp');
    mkdirSync(tmp, { recursive: true });
    env.TMP = env.TEMP = tmp;
  }
  return env;
}
