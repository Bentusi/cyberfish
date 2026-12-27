import serial, time, sys

port = sys.argv[1] if len(sys.argv) > 1 else "/dev/ttyUSB0"
secs = int(sys.argv[2]) if len(sys.argv) > 2 else 40
s = serial.Serial(port, 115200, timeout=0.3)
s.dtr = False
s.rts = True
time.sleep(0.15)
s.rts = False
buf = ""
t0 = time.time()
while time.time() - t0 < secs:
    buf += s.read(s.in_waiting or 1).decode(errors="replace")
s.close()
print(buf)
