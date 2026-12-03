"""Sends one console line to the open live page and prints its reply.

    python tools/live/send.py "fly"
    python tools/live/send.py "give torch 64" "time 12"
    python tools/live/send.py --port 8891 "seed"    a server other than play-live's

Exit 0 when every line ran, 1 when one failed or the page did not answer
within 8 s (no live page open, or the build has no live hooks yet).
"""

import argparse
import sys
import time
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=0, help="default: dev/live-port.txt")
    ap.add_argument("lines", nargs="+")
    a = ap.parse_args()
    port = a.port or (ROOT / "dev" / "live-port.txt").read_text(encoding="utf-8").strip()
    base = f"http://127.0.0.1:{port}"
    ok = True
    for line in a.lines:
        req = urllib.request.Request(base + "/cmd", data=line.encode("utf-8"), method="POST")
        cid = urllib.request.urlopen(req, timeout=5).read().decode()
        deadline = time.time() + 8
        reply = None
        while time.time() < deadline:
            r = urllib.request.urlopen(f"{base}/result?id={cid}", timeout=5)
            if r.status == 200:
                reply = r.read().decode("utf-8")
                break
            time.sleep(0.25)
        if reply is None:
            print(f"> {line}\nNO ANSWER from the page")
            ok = False
            continue
        print(f"> {line}\n{reply}")
        if reply.startswith("FAIL"):
            ok = False
    print("SEND PASS" if ok else "SEND FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
