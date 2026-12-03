import serial, time, sys
s = serial.Serial(sys.argv[1], 115200, timeout=2); n = 0
while True:
    d = s.read(65536); n += len(d)
    if not d: break
print("drained", n)
