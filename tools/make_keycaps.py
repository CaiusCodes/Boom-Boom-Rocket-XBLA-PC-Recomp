"""Draws the keyboard keycap icons that replace the in-song A/B/X/Y balls and
writes them as DXT5 blocks in the Xbox 360 byte order (src/keycap_icons.inc).

Each icon is a 64x64 cell of ui.xpr's xbox360_buttons sheet: a glossy keycap
in the ball's colour with a dark arrow, the same size and shading as the ball.
Run: python tools/make_keycaps.py [preview.png]
"""
import math, os, struct, sys
from PIL import Image, ImageDraw, ImageFilter

S = 8          # supersampling
CELL = 64
# Ball colours (sampled from the original cells): (light, mid, dark).
COLOURS = {
    'A': ((150, 245, 140), (40, 200, 40), (10, 110, 15)),     # green, Down
    'B': ((255, 150, 150), (215, 30, 30), (120, 5, 5)),       # red, Right
    'X': ((150, 205, 255), (30, 130, 230), (10, 60, 140)),    # blue, Left
    'Y': ((255, 240, 150), (250, 190, 20), (170, 105, 0)),    # yellow, Up
}
ARROW = {'A': 270, 'B': 0, 'X': 180, 'Y': 90}  # degrees, 0 = right, 90 = up
ORDER = ['A', 'B', 'X', 'Y']                   # left to right in the sheet row


def lerp(a, b, t):
    return tuple(int(round(x + (y - x) * t)) for x, y in zip(a, b))


def keycap(letter):
    light, mid, dark = COLOURS[letter]
    n = CELL * S
    img = Image.new('RGBA', (n, n), (0, 0, 0, 0))
    # Keycap footprint matches the ball (about 38 px across, centred).
    half = 19 * S
    c = n // 2
    box = (c - half, c - half, c + half, c + half)
    r = 9 * S
    # Rim: dark outline.
    mask = Image.new('L', (n, n), 0)
    ImageDraw.Draw(mask).rounded_rectangle(box, r, fill=255)
    body = Image.new('RGBA', (n, n))
    bd = body.load()
    for y in range(c - half, c + half):
        t = (y - (c - half)) / (2 * half)
        # Top lighter, bottom darker, like the ball's shading.
        col = lerp(light, mid, min(1, t * 1.6)) if t < 0.62 else lerp(mid, dark, (t - 0.62) / 0.38)
        for x in range(c - half, c + half):
            bd[x, y] = col + (255,)
    img.paste(body, (0, 0), mask)
    # Inner key face: slightly inset and lighter at the top, the keycap's top surface.
    inset = 5 * S
    face = (box[0] + inset, box[1] + inset - S, box[2] - inset, box[3] - inset - 2 * S)
    fmask = Image.new('L', (n, n), 0)
    ImageDraw.Draw(fmask).rounded_rectangle(face, 6 * S, fill=255)
    fbody = Image.new('RGBA', (n, n))
    fd = fbody.load()
    for y in range(face[1], face[3]):
        t = (y - face[1]) / (face[3] - face[1])
        col = lerp(lerp(light, mid, 0.35), mid, t)
        for x in range(face[0], face[2]):
            fd[x, y] = col + (255,)
    img.paste(fbody, (0, 0), fmask)
    # Gloss: soft white highlight on the upper part of the face.
    gloss = Image.new('L', (n, n), 0)
    gx0, gy0 = face[0] + 2 * S, face[1] + S
    ImageDraw.Draw(gloss).rounded_rectangle((gx0, gy0, face[2] - 2 * S, face[1] + 11 * S), 5 * S, fill=90)
    gloss = gloss.filter(ImageFilter.GaussianBlur(2 * S))
    white = Image.new('RGBA', (n, n), (255, 255, 255, 255))
    img = Image.composite(Image.alpha_composite(img, Image.merge('RGBA', (*white.split()[:3], gloss))), img, mask)
    # Arrow: dark grey, like the ball letters, centred on the key face.
    ac = ((face[0] + face[2]) / 2, (face[1] + face[3]) / 2)
    pts = [(10, 0), (1, 9), (1, 4), (-9, 4), (-9, -4), (1, -4), (1, -9)]  # pointing right, in px
    a = math.radians(ARROW[letter])
    poly = []
    for px, py in pts:
        x = px * math.cos(a) - py * math.sin(a)
        y = -(px * math.sin(a) + py * math.cos(a))
        poly.append((ac[0] + x * S, ac[1] + y * S))
    arrow = Image.new('RGBA', (n, n), (0, 0, 0, 0))
    ad = ImageDraw.Draw(arrow)
    shadow = [(x, y + 1.5 * S) for x, y in poly]
    ad.polygon(shadow, fill=tuple(int(v * 0.55) for v in light) + (150,))
    ad.polygon(poly, fill=(70, 70, 72, 255))
    img = Image.alpha_composite(img, arrow)
    # Soft outer edge, like the ball's antialiased rim.
    return img.resize((CELL, CELL), Image.LANCZOS)


# --- DXT5 encoding -----------------------------------------------------------

def to565(c):
    r, g, b = c
    return ((r * 31 + 127) // 255) << 11 | ((g * 63 + 127) // 255) << 5 | ((b * 31 + 127) // 255)


def from565(v):
    return ((v >> 11) & 31) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31


def encode_block(px):
    # Alpha: 8-value ramp between min and max.
    alphas = [p[3] for p in px]
    a0, a1 = max(alphas), min(alphas)
    if a0 == a1:
        aidx = [0] * 16
    else:
        ramp = [a0, a1] + [((6 - i) * a0 + (i + 1) * a1) // 7 for i in range(6)]
        aidx = [min(range(8), key=lambda k: abs(ramp[k] - a)) for a in alphas]
    abits = 0
    for i, k in enumerate(aidx):
        abits |= k << (3 * i)
    # Colour: endpoints along the principal axis of the visible pixels.
    vis = [p[:3] for p in px if p[3] > 8] or [p[:3] for p in px]
    mean = [sum(c[i] for c in vis) / len(vis) for i in range(3)]
    axis = [0.0, 0.0, 0.0]
    for _ in range(4):  # power iteration on the covariance
        cov_axis = [0.0, 0.0, 0.0]
        for c in vis:
            d = [c[i] - mean[i] for i in range(3)]
            dot = sum(d[i] * (axis[i] if any(axis) else 1) for i in range(3))
            for i in range(3):
                cov_axis[i] += d[i] * dot
        norm = math.sqrt(sum(v * v for v in cov_axis)) or 1
        axis = [v / norm for v in cov_axis]
    proj = [sum((c[i] - mean[i]) * axis[i] for i in range(3)) for c in vis]
    lo = [max(0, min(255, mean[i] + min(proj) * axis[i])) for i in range(3)]
    hi = [max(0, min(255, mean[i] + max(proj) * axis[i])) for i in range(3)]
    c0, c1 = to565([int(v) for v in hi]), to565([int(v) for v in lo])
    if c0 < c1:
        c0, c1 = c1, c0
    if c0 == c1:
        cidx = [0] * 16
    else:
        p0, p1 = from565(c0), from565(c1)
        pal = [p0, p1, tuple((2 * x + y) // 3 for x, y in zip(p0, p1)), tuple((x + 2 * y) // 3 for x, y in zip(p0, p1))]
        cidx = [min(range(4), key=lambda k: sum((pal[k][i] - p[i]) ** 2 for i in range(3))) for p in px]
    cbits = 0
    for i, k in enumerate(cidx):
        cbits |= k << (2 * i)
    block = bytes([a0, a1]) + abits.to_bytes(6, 'little') + struct.pack('<HHI', c0, c1, cbits)
    # Xbox 360 textures are 16-bit big-endian words (8-in-16 swap).
    return bytes(block[i ^ 1] for i in range(16))


def encode_cell(img):
    px = img.load()
    blocks = []
    for by in range(CELL // 4):
        for bx in range(CELL // 4):
            blocks.append(encode_block([px[bx * 4 + (i & 3), by * 4 + (i >> 2)] for i in range(16)]))
    return blocks


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    out = os.path.join(here, '..', 'src', 'keycap_icons.inc')
    if len(sys.argv) > 2:
        out = sys.argv[2]
    icons = [keycap(l) for l in ORDER]
    if len(sys.argv) > 1:
        sheet = Image.new('RGBA', (CELL * 4, CELL), (20, 20, 30, 255))
        for i, im in enumerate(icons):
            sheet.alpha_composite(im, (i * CELL, 0))
        sheet.resize((CELL * 16, CELL * 4), Image.NEAREST).save(sys.argv[1])
    with open(out, 'w', newline='\n') as f:
        f.write('// Generated by tools/make_keycaps.py: do not edit.\n')
        f.write('// Keycap icons for the A, B, X and Y cells of ui.xpr\'s xbox360_buttons sheet:\n')
        f.write('// 16x16 DXT5 blocks per cell, row-major, already in the Xbox 360 byte order.\n')
        f.write('static const uint8_t kKeycapIconBlocks[4][256][16] = {\n')
        for letter, im in zip(ORDER, icons):
            f.write('  { // %s\n' % letter)
            for b in encode_cell(im):
                f.write('    {' + ','.join('0x%02X' % v for v in b) + '},\n')
            f.write('  },\n')
        f.write('};\n')
    print('wrote', out)


if __name__ == '__main__':
    main()
