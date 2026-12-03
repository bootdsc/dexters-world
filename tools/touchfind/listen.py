"""Print the touch finder's lines. DTR and RTS stay low: a raised RTS resets the ADV.

    python -B tools/touchfind/listen.py COM31 [seconds]
"""
import sys
import time

import serial

sys.stdout.reconfigure(encoding="utf-8")
port = sys.argv[1] if len(sys.argv) > 1 else "COM31"
secs = float(sys.argv[2]) if len(sys.argv) > 2 else 15.0

s = serial.Serial()
s.port = port
s.baudrate = 115200
s.timeout = 0.2
s.dtr = False
s.rts = False
s.open()
end = time.time() + secs
seen = False
found = False
buf = b""
while time.time() < end:
    buf += s.read(4096)
    while b"\n" in buf:
        line, buf = buf.split(b"\n", 1)
        text = line.decode("utf-8", "replace").rstrip()
        if text:
            seen = True
            found = found or text.startswith("[found]")
            print(text)
s.close()
if not seen:
    print(f"VERDICT FAIL: nothing from {port} in {secs:.0f} s")
    sys.exit(1)
print("VERDICT PASS: chip found" if found else "VERDICT FAIL: no 0x38 on any pair")
sys.exit(0 if found else 1)
