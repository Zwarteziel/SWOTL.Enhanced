# a short Standard MIDI file (type 0): strings, a chord, a melody, drums
import struct, sys
def vlq(n):
    out = [n & 0x7F]; n >>= 7
    while n: out.insert(0, (n & 0x7F) | 0x80); n >>= 7
    return bytes(out)
ev = []
t = 0
def e(dt, *b):
    ev.append(vlq(dt) + bytes(b))
e(0, 0xFF, 0x51, 3, 0x07, 0xA1, 0x20)      # 120 bpm
e(0, 0xC0, 48); e(0, 0xC1, 61)
for n in (48, 52, 55): e(0, 0x90, n, 90)
for i, n in enumerate((72, 74, 76, 77, 79, 77, 76, 74)):
    e(0 if i == 0 else 0, 0x91, n, 100); e(0, 0x99, 36 if i % 2 == 0 else 38, 110)
    e(240, 0x81, n, 0)
for n in (48, 52, 55): e(0, 0x80, n, 0)
e(0, 0xFF, 0x2F, 0)
trk = b''.join(ev)
open(sys.argv[1], 'wb').write(b'MThd' + struct.pack('>IHHH', 6, 0, 1, 480) + b'MTrk' + struct.pack('>I', len(trk)) + trk)
