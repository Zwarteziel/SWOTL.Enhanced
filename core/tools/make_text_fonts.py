#!/usr/bin/env python3
"""Writes pc/text_fonts.inc: the characters of the PC's text screens, from the
Ultimate Oldschool PC Font Pack by VileR (https://int10h.org/oldschool-pc-fonts/,
CC BY-SA 4.0), whose outlines follow the pixels of the originals exactly.

  make_text_fonts.py <folder with Px_IBM_VGA9.ttf, Px_IBM_EGA8.ttf, Px_IBM_CGA.ttf> <out>
  (Debian and Ubuntu: package fonts-pc; needs fontTools)
"""
import sys
from fontTools.pens.recordingPen import DecomposingRecordingPen
from fontTools.ttLib import TTFont

LOW = "\0☺☻♥♦♣♠•◘○◙♂♀♪♫☼►◄↕‼¶§▬↨↑↓→←∟↔▲▼"          # 00-1F as pictures
CP437 = LOW + "".join(chr(c) for c in range(32, 127)) + "⌂" + bytes(range(128, 256)).decode("cp437")

# the pack keeps the originals of these, which look unlike Greek letters, under other codes
AS_PC = dict(zip(range(0xE0, 0xEF), "\u0251\u03D0\u1D26\u1D28\u2211\u01A1\u00B5\u1D1B\u0278\u03F4\u2126\u1E9F\u221E\u2205\u2208"))
# version 1 of the pack has slips in the CGA characters; as in version 2:
CGA_V2 = {0x32: [0x78, 0xCC, 0x0C, 0x38, 0x60, 0xCC, 0xFC, 0x00], 0x3B: [0x00, 0x30, 0x30, 0x00, 0x00, 0x30, 0x30, 0x60], 0xED: [0x06, 0x0C, 0x7E, 0xDB, 0xDB, 0x7E, 0x60, 0xC0]}


def glyph(font, ch, w, h):
    unit = font["hmtx"][font.getBestCmap()[32]][0] // w
    top = font["hhea"].ascent
    pen = DecomposingRecordingPen(font.getGlyphSet())
    font.getGlyphSet()[font.getBestCmap()[ord(ch)]].draw(pen)
    lines, first, last = [], None, None
    for op, pts in pen.value:
        if op == "moveTo":
            first = last = pts[0]
        elif op == "lineTo":
            lines.append((last, pts[0])); last = pts[0]
        elif op == "closePath":
            lines.append((last, first))
        elif op != "endPath":
            raise SystemExit(f"{ch}: a curve in a pixel font")
    rows = []
    for y in range(h):
        bits = 0
        cy = top - (y + .5) * unit
        for x in range(w):
            cx, wind = (x + .5) * unit, 0
            for (x0, y0), (x1, y1) in lines:
                if (y0 > cy) != (y1 > cy) and x0 + (cy - y0) * (x1 - x0) / (y1 - y0) > cx:
                    wind += 1 if y1 > y0 else -1
            bits = bits << 1 | (wind != 0)
        rows.append(bits)
    return rows


def main():
    folder, out = sys.argv[1:]
    with open(out, "w") as f:
        f.write("/* The characters of the PC's text screens (code page 437), made by\n"
                " * tools/make_text_fonts.py from the Ultimate Oldschool PC Font Pack, (c) VileR,\n"
                " * https://int10h.org/oldschool-pc-fonts/, CC BY-SA 4.0: see\n"
                " * third_party/LICENSE.oldschool-pc-fonts. Changed: from outlines to bits, the\n"
                " * leftmost pixel in the highest bit. */\n")
        for name, var, w, h in (("Px_IBM_VGA9", "font_vga16", 9, 16), ("Px_IBM_EGA8", "font_ega14", 8, 14), ("Px_IBM_CGA", "font_cga8", 8, 8)):
            font = TTFont(f"{folder}/{name}.ttf")
            f.write(f"static const uint8_t {var}[256][{h}] = {{\n")
            for c in range(256):
                rows = [0] * h if c in (0, 255) else CGA_V2[c] if h == 8 and c in CGA_V2 else glyph(font, AS_PC.get(c, CP437[c]), w, h)
                if w == 9:      # the card makes the ninth column itself: empty, or for C0-DF the eighth again
                    for r in rows:
                        if (r & 1) != ((r >> 1 & 1) if 0xC0 <= c <= 0xDF else 0):
                            raise SystemExit(f"{name} {c:02X}: unexpected ninth column")
                    rows = [r >> 1 for r in rows]
                f.write("{" + ",".join(f"0x{r:02X}" for r in rows) + "},\n")
            f.write("};\n")


main()
