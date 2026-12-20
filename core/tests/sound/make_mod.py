# a tiny ProTracker module: one looped sine sample, one pattern of notes
import math, struct, sys
title = b'zwz sound test'.ljust(20, b'\0')
smp_len = 32   # words
samples = b''
samples += b'sine'.ljust(22, b'\0') + struct.pack('>HBBHH', smp_len, 0, 64, 0, smp_len)
for i in range(30):
    samples += b'\0' * 22 + struct.pack('>HBBHH', 0, 0, 0, 0, 1)
order = bytes([0]) + b'\0' * 127
head = title + samples + bytes([1, 127]) + order + b'M.K.'
periods = [428, 381, 339, 320, 285, 254, 226, 214]   # C-2 .. C-3
pat = b''
for row in range(64):
    for ch in range(4):
        if ch == 0 and row % 4 == 0:
            p = periods[(row // 4) % 8]
            pat += bytes([0x00 | (p >> 8), p & 0xFF, 0x10, 0x00])   # sample 1
        elif ch == 1 and row % 16 == 0:
            p = periods[0] * 2
            pat += bytes([0x00 | (p >> 8), p & 0xFF, 0x10, 0xC0 | 0x00 ]) if False else bytes([0x00 | (p >> 8), p & 0xFF, 0x10, 0x00])
        else:
            pat += b'\0\0\0\0'
wave = bytes((int(round(100 * math.sin(2 * math.pi * i / 64))) & 0xFF) for i in range(64))
open(sys.argv[1], 'wb').write(head + pat + wave)
