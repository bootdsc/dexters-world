"""Live play on the PC.

Serves web/dist/index.html with tools/live/live.js added. The page reloads
itself when a new build lands, carrying the world over (seed, player, edits),
and runs console lines sent with send.py while you play.

    play-live.cmd                         starts this and opens the window
    python tools/live/serve.py --port N   the server alone
    python tools/live/send.py "fly"       one console line to the open page

Binds 127.0.0.1 only. Writes nothing to disk: the carried world lives in this
process, so stopping the server ends it. The port in use is in
dev/live-port.txt for send.py (dev/ is gitignored).
"""

import argparse
import json
import os
import socket
import subprocess
import sys
import threading
import time
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from localenv import find_browser, temp_env  # noqa: E402

PAGE = ROOT / "web" / "dist" / "index.html"
CLIENT = Path(__file__).with_name("live.js")
PORT_FILE = ROOT / "dev" / "live-port.txt"
PROFILE = ROOT / "dev" / "play-profile"
STABLE_S = 1.5          # a build counts once the file has not moved this long

LOCK = threading.Lock()
STATE = {"world": "", "cmds": [], "next": 1, "results": {}, "version": ""}


def page_version():
    """mtime and size, once the file has held still for STABLE_S; the old
    version while emcc is still writing it."""
    try:
        st = PAGE.stat()
    except OSError:
        return STATE["version"]
    v = f"{st.st_mtime_ns}-{st.st_size}"
    if time.time() - st.st_mtime < STABLE_S:
        return STATE["version"] or v
    return v


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a):      # no request log
        pass

    def send(self, code, body, ctype="text/plain; charset=utf-8"):
        if isinstance(body, str):
            body = body.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def body(self):
        n = int(self.headers.get("Content-Length") or 0)
        return self.rfile.read(n).decode("utf-8") if n else ""

    def do_GET(self):
        path, _, query = self.path.partition("?")
        if path in ("/", "/index.html"):
            html = PAGE.read_text(encoding="utf-8")
            tag = '<script src="/live.js"></script>'
            i = html.rfind("</body>")
            html = html[:i] + tag + html[i:] if i >= 0 else html + tag
            with LOCK:
                STATE["version"] = page_version()
            return self.send(200, html, "text/html; charset=utf-8")
        if path == "/live.js":
            return self.send(200, CLIENT.read_text(encoding="utf-8"),
                             "text/javascript; charset=utf-8")
        if path == "/version":
            with LOCK:
                return self.send(200, page_version())
        if path == "/state":
            with LOCK:
                return self.send(200, STATE["world"])
        if path == "/cmd":
            # The lines not answered yet: a line sent while the page reloads
            # runs once the new page is up.
            with LOCK:
                todo = [c for c in STATE["cmds"] if c["id"] not in STATE["results"]]
            return self.send(200, json.dumps(todo), "application/json")
        if path == "/result":
            cid = int(query.split("=", 1)[1]) if query.startswith("id=") else 0
            with LOCK:
                r = STATE["results"].get(cid)
            return self.send(200 if r is not None else 204, r or "")
        return self.send(404, "not found")

    def do_POST(self):
        path, _, query = self.path.partition("?")
        text = self.body()
        if path == "/state":
            with LOCK:
                STATE["world"] = text
            return self.send(200, "ok")
        if path == "/cmd":
            with LOCK:
                cid = STATE["next"]
                STATE["next"] += 1
                STATE["cmds"].append({"id": cid, "text": text})
                del STATE["cmds"][:-64]
            return self.send(200, str(cid))
        if path == "/result":
            cid = int(query.split("=", 1)[1]) if query.startswith("id=") else 0
            with LOCK:
                STATE["results"][cid] = text
                for k in sorted(STATE["results"])[:-64]:
                    del STATE["results"][k]
            return self.send(200, "ok")
        return self.send(404, "not found")


def free_port(start):
    for p in range(start, start + 20):
        with socket.socket() as s:
            try:
                s.bind(("127.0.0.1", p))
                return p
            except OSError:
                continue
    raise SystemExit(f"no free port in {start}..{start + 19}")


def open_window(url):
    # In the browser local.env names (DW_CHROME) or one found installed, as an
    # app window with its own profile; with none, the system's default browser.
    chrome = find_browser()
    if not chrome:
        webbrowser.open(url)
        return
    env = temp_env(dict(os.environ))
    subprocess.Popen([
        str(chrome), f"--user-data-dir={PROFILE}",
        f"--disk-cache-dir={PROFILE / 'cache'}", "--no-first-run",
        "--no-default-browser-check", "--disable-features=Translate",
        "--window-position=0,0", "--start-maximized", f"--app={url}",
    ], env=env)


def main():
    global PAGE, PORT_FILE
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8791)
    ap.add_argument("--open", action="store_true", help="open the play window")
    # tools/live/test_live.mjs: its own page copy and port file, so a test
    # never reloads or redirects the window being played.
    ap.add_argument("--page", type=Path, default=PAGE)
    ap.add_argument("--port-file", type=Path, default=PORT_FILE)
    a = ap.parse_args()
    PAGE, PORT_FILE = a.page.resolve(), a.port_file.resolve()
    port = free_port(a.port)
    srv = ThreadingHTTPServer(("127.0.0.1", port), Handler)
    PORT_FILE.parent.mkdir(parents=True, exist_ok=True)
    PORT_FILE.write_text(str(port), encoding="utf-8")
    STATE["version"] = page_version()
    url = f"http://127.0.0.1:{port}/"
    if sys.stdout:
        sys.stdout.reconfigure(encoding="utf-8")
        print("LIVE", url, flush=True)
    if a.open:
        open_window(url)
    srv.serve_forever()


if __name__ == "__main__":
    main()
