"""This machine's own settings, for the Python tools.

Where the browser, Emscripten and the scratch folder are differs from one
machine to the next, so no tool names a path of its own. Each asks here:

    local("DW_EMSDK")     the value, or "" when it is not set
    temp_env(env)         TMP and TEMP moved under DW_CACHE, when that is set
    find_browser()        the Chrome or Chromium to open, or None

A value comes from the environment first, then from local.env at the project
root (KEY=VALUE lines, # for a comment; local.env.example lists the keys).
local.env is gitignored: it describes one machine. tools/local.mjs is the
same thing for the Node scripts, and tools/pio.cmd and play-pc.cmd read the
file themselves.
"""
import os
import shutil
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FILE = ROOT / "local.env"

_values = None


def _read():
    global _values
    if _values is None:
        _values = {}
        if FILE.exists():
            for line in FILE.read_text(encoding="utf-8-sig").splitlines():
                line = line.strip()
                if not line or line.startswith("#") or "=" not in line:
                    continue
                key, value = line.split("=", 1)
                _values[key.strip()] = value.strip()
    return _values


def local(key, default=""):
    return os.environ.get(key) or _read().get(key) or default


def temp_env(env, sub="tmp"):
    """env with TMP and TEMP under DW_CACHE (made if missing); env as it was
    when DW_CACHE is not set."""
    cache = local("DW_CACHE")
    if cache:
        tmp = Path(cache) / sub
        tmp.mkdir(parents=True, exist_ok=True)
        env["TMP"] = env["TEMP"] = str(tmp)
    return env


def find_browser():
    """DW_CHROME, else a Chrome, Chromium or Edge where they usually install."""
    named = local("DW_CHROME")
    if named:
        return Path(named) if Path(named).exists() else None
    places = []
    for var in ("PROGRAMFILES", "PROGRAMFILES(X86)", "LOCALAPPDATA"):
        base = os.environ.get(var)
        if base:
            places += [Path(base) / "Google" / "Chrome" / "Application" / "chrome.exe",
                       Path(base) / "Chromium" / "Application" / "chrome.exe",
                       Path(base) / "Microsoft" / "Edge" / "Application" / "msedge.exe"]
    places += [Path("/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"),
               Path("/Applications/Chromium.app/Contents/MacOS/Chromium")]
    for p in places:
        if p.exists():
            return p
    for name in ("google-chrome", "chromium", "chromium-browser", "chrome"):
        found = shutil.which(name)
        if found:
            return Path(found)
    return None
