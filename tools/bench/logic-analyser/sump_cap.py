import serial, struct, time, sys
def L(op, v): return bytes([op]) + struct.pack("<I", v & 0xFFFFFFFF)
port, maxrate, rate, samples = sys.argv[1], 80_000_000, int(sys.argv[2]), int(sys.argv[3])
s = serial.Serial(port, 115200, timeout=1)
s.write(b"\x00"*5); time.sleep(0.2); s.reset_input_buffer()
s.write(b"\x02"); print("ID", s.read(4))
div = maxrate // rate - 1
cnt = min(samples // 4, 65536) - 1
for c in [L(0x80, div), L(0x81, cnt | cnt << 16), L(0x85, samples), L(0x82, 0x38), L(0xC0, 0), L(0xC1, 0), L(0xC2, 0x08000000)]:
    s.write(c)
s.write(b"\x01")
need = (samples * 4 + 7) // 8
s.timeout = samples / rate + 5
t0 = time.time(); d = s.read(need)
print(f"rate={rate} samples={samples} got {len(d)}/{need} bytes in {time.time()-t0:.2f}s")
if d:
    bits = [(b >> sh) & 0xF for b in d for sh in (0, 4)]
    ch3 = [(v >> 3) & 1 for v in bits]
    edges = sum(1 for a, b in zip(ch3, ch3[1:]) if a != b)
    hi = sum(ch3) / len(ch3)
    print(f"D3 edges={edges} high_fraction={hi:.4f} est_freq={edges/2/(samples/rate):.1f}Hz; other ch nonzero: {[sum((v>>c)&1 for v in bits) for c in range(4)]}")
