import serial, struct, time, sys, collections
def L(op, v): return bytes([op]) + struct.pack("<I", v & 0xFFFFFFFF)
port, rate, samples, out = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
s = serial.Serial(port, 115200, timeout=1)
s.write(b"\x00"*5); time.sleep(0.3); s.reset_input_buffer()
div = 80_000_000 // rate - 1; cnt = min(samples // 4, 65536) - 1
for c in [L(0x80, div), L(0x81, cnt | cnt << 16), L(0x85, samples), L(0x82, 0x38), L(0xC0, 0), L(0xC1, 0), L(0xC2, 0x08000000)]: s.write(c)
s.write(b"\x01"); need = (samples * 4 + 7) // 8
s.timeout = 60; t0 = time.time(); d = s.read(need); dt = time.time() - t0
open(out, "wb").write(d)
print(f"got {len(d)}/{need} in {dt:.2f}s = {len(d)/dt/1024:.1f} KiB/s")
v = [(b >> sh) & 0xF for b in d for sh in (0, 4)]
d3 = [(x >> 3) & 1 for x in v]
runs = []; cur = d3[0]; n = 0; starts = []; pos = 0
for i, b in enumerate(d3):
    if b == cur: n += 1
    else: runs.append((cur, n, i - n)); cur = b; n = 1
hist = collections.Counter((lvl, ln) for lvl, ln, _ in runs[1:])
print("D3 run lengths (level,len):count", sorted(hist.items(), key=lambda kv: -kv[1])[:8])
odd = [(lvl, ln, st) for lvl, ln, st in runs[1:] if not (110 <= ln <= 120 or 80 <= ln <= 88)]
print("odd runs:", len(odd), odd[:12])
other = [i for i, x in enumerate(v) if x & 7]
print("D0-2 nonzero samples:", len(other), "first at", other[:5], "last", other[-3:] if other else None)
zr = []; i = 0
while i < len(d):
    if d[i] == 0:
        j = i
        while j < len(d) and d[j] == 0: j += 1
        if j - i > 60: zr.append((i, j - i))
        i = j
    else: i += 1
print("zero-byte runs >60 (offset,len):", zr)
sr = []; i = 0
while i < len(d):
    if d[i] == 0x55:
        j = i
        while j < len(d) and d[j] == 0x55: j += 1
        if j - i >= 8: sr.append((i, j - i))
        i = j
    else: i += 1
print("sentinel 0x55 runs >=8 (offset,len):", sr[:12], "total", sum(n for _, n in sr))
