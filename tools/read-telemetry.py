"""Reads the dev build's telemetry lines from the board and prints a summary.

    python -B tools/read-telemetry.py COM31 [seconds]

Listens only: sends nothing to the board. Prints each fps / maxdist pair as it
arrives, then the min, mean and max of fps and maxdist over the window. Exit
code 1 when no telemetry line arrived.
"""
import re
import sys
import time

sys.stdout.reconfigure(encoding="utf-8")

try:
    import serial
except ImportError:
    print("VERDICT FAIL: pyserial is not installed")
    sys.exit(1)

port = sys.argv[1] if len(sys.argv) > 1 else "COM31"
secs = float(sys.argv[2]) if len(sys.argv) > 2 else 30.0

LINE = re.compile(r"^fps=(\d+) .*?f_period_us=(\d+) f_draw_us=(\d+) .*?maxdist=([\d.]+)")

s = serial.Serial()
s.port = port
s.baudrate = 115200
s.timeout = 0.5
s.dtr = False
s.rts = False
s.open()

fps, dist = [], []
end = time.time() + secs
buf = b""
while time.time() < end:
    buf += s.read(4096)
    while b"\n" in buf:
        raw, buf = buf.split(b"\n", 1)
        line = raw.decode("utf-8", "replace").strip()
        m = LINE.match(line)
        if m:
            f, d = int(m.group(1)), float(m.group(4))
            fps.append(f)
            dist.append(d)
            print("fps %3d  period %6.1f ms  draw %6.1f ms  dist %4.1f"
                  % (f, int(m.group(2)) / 1000, int(m.group(3)) / 1000, d))
        elif line.startswith("[") or "boot" in line.lower():
            print(line)
s.close()

if not fps:
    print("VERDICT FAIL: no telemetry from %s in %.0f s" % (port, secs))
    sys.exit(1)
print("VERDICT OK: %d lines; fps min %d mean %.1f max %d; dist min %.1f mean %.1f max %.1f"
      % (len(fps), min(fps), sum(fps) / len(fps), max(fps),
         min(dist), sum(dist) / len(dist), max(dist)))
