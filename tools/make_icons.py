# Original icons for BOB Enhanced and BH1942 Enhanced: a national insignia of
# the period with a fighter seen from above, drawn as vectors at 1024 px and
# scaled down. GPL-3.0-or-later.
import sys, math
from PIL import Image, ImageDraw

S = 1024

def ell(d, cx, cy, rx, ry, fill):
    d.ellipse((cx - rx, cy - ry, cx + rx, cy + ry), fill=fill)

def rot(img, deg):
    return img.rotate(deg, resample=Image.BICUBIC, center=(S / 2, S / 2))

def spitfire(col):
    """elliptical wing and tail, long nose (seen from above, nose up)"""
    im = Image.new('RGBA', (S, S), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
    ell(d, 512, 470, 430, 105, col)                  # wing
    d.polygon([(512, 150), (470, 250), (462, 700), (490, 860), (534, 860), (562, 700), (554, 250)], fill=col)  # fuselage
    ell(d, 512, 820, 150, 48, col)                   # tailplane
    ell(d, 512, 160, 26, 26, col)                    # spinner
    d.rectangle((380, 132, 644, 150), fill=col)      # propeller
    return im

def dauntless(col):
    """straight tapered wing with blunt tips, radial engine (seen from above)"""
    im = Image.new('RGBA', (S, S), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
    d.polygon([(90, 470), (130, 430), (440, 395), (584, 395), (894, 430), (934, 470), (920, 515), (584, 545), (440, 545), (104, 515)], fill=col)  # wing
    d.polygon([(450, 210), (574, 210), (566, 700), (540, 860), (484, 860), (458, 700)], fill=col)  # fuselage
    d.polygon([(340, 800), (370, 770), (654, 770), (684, 800), (670, 845), (354, 845)], fill=col)  # tailplane
    ell(d, 512, 215, 78, 40, col)                    # cowling
    d.rectangle((380, 160, 644, 178), fill=col)      # propeller
    return im

def raf_roundel():
    im = Image.new('RGBA', (S, S), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
    for r, c in ((500, (232, 190, 40)), (440, (30, 50, 120)), (300, (240, 240, 235)), (170, (190, 30, 40))):
        ell(d, 512, 512, r, r, c + (255,))
    return im

def us_star():
    im = Image.new('RGBA', (S, S), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
    ell(d, 512, 512, 500, 500, (240, 240, 235, 255))
    ell(d, 512, 512, 470, 470, (30, 50, 120, 255))
    pts = []
    for i in range(10):
        r = 450 if i % 2 == 0 else 450 * 0.382
        a = -math.pi / 2 + i * math.pi / 5
        pts.append((512 + r * math.cos(a), 512 + r * math.sin(a)))
    d.polygon(pts, fill=(240, 240, 235, 255))
    return im

def shrink(im, f):
    small = im.resize((int(S * f), int(S * f)), Image.LANCZOS)
    out = Image.new('RGBA', (S, S), (0, 0, 0, 0)); o = (S - small.size[0]) // 2
    out.paste(small, (o, o), small); return out

def compose(badge, plane, angle):
    base = badge.copy()
    p0 = plane
    plane = lambda col: shrink(p0(col), 0.82)
    shadow = rot(plane((0, 0, 0, 110)), angle).resize((S, S))
    sh = Image.new('RGBA', (S, S), (0, 0, 0, 0)); sh.paste(shadow, (22, 30), shadow)
    base = Image.alpha_composite(base, sh)
    base = Image.alpha_composite(base, rot(plane((38, 40, 42, 255)), angle))
    return base

def sizes(big, badge, name):
    # .ico: 256, 48, 32, 16
    # 16 px: the insignia alone, the plane would only blur it
    out = [big.resize((n, n), Image.LANCZOS) for n in (256, 48, 32)] + [badge.resize((16, 16), Image.LANCZOS)]
    out[0].save(name + '.ico', sizes=[(256, 256), (48, 48), (32, 32), (16, 16)], append_images=out[1:])
    out[0].save(name + '-256.png'); out[2].save(name + '-32.png'); out[3].save(name + '-16.png')
    return out

GAMES = {'bob': (raf_roundel, spitfire), 'bh': (us_star, dauntless)}

if __name__ == '__main__':
    # make_icons.py <bob|bh> <out dir>: <game>.ico (256/48/32/16) for the .exe
    # and icon.inc (48/32/16 as C arrays, 0xAARRGGBB) for the window
    import os
    game, out = sys.argv[1], sys.argv[2]
    badge, plane = GAMES[game]
    ims = sizes(compose(badge(), plane, -35), badge(), os.path.join(out, game))
    for f in ('-256.png', '-32.png', '-16.png'): os.remove(os.path.join(out, game + f))
    with open(os.path.join(out, 'icon.inc'), 'w') as f:
        f.write('/* made by core/tools/make_icons.py %s - do not edit */\n' % game)
        names = []
        for im in ims[1:]:
            n = im.size[0]; names.append(n)
            im = im.convert('RGBA'); px = [im.getpixel((x, y)) for y in range(n) for x in range(n)]
            f.write('static const uint32_t icon%d[%d] = {\n' % (n, n * n))
            for r in range(n):
                f.write('    ' + ', '.join('0x%02X%02X%02X%02Xu' % (a, rr, g, b) for rr, g, b, a in px[r * n:(r + 1) * n]) + ',\n')
            f.write('};\n')
        f.write('static const uint32_t *const icon_px[] = {%s};\n' % ', '.join('icon%d' % n for n in names))
        f.write('static const int icon_px_size[] = {%s, 0};\n' % ', '.join(str(n) for n in names))
