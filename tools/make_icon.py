"""Draws the launcher's icon (assets/icon.ico, assets/icon.png): a football on
a pitch-green rounded square, made here from shapes only (no artwork from any
game). Run from the repository's root: python tools/make_icon.py
Needs Pillow."""
import math

from PIL import Image, ImageDraw

SIZE = 1024
GREEN = (24, 122, 64, 255)
GREEN_LINE = (52, 156, 92, 255)
WHITE = (244, 246, 250, 255)
INK = (24, 28, 38, 255)


def regular_polygon(cx, cy, r, sides, rotation):
    return [(cx + r * math.cos(rotation + 2 * math.pi * k / sides),
             cy + r * math.sin(rotation + 2 * math.pi * k / sides)) for k in range(sides)]


def draw(size):
    s = size / SIZE
    img = Image.new('RGBA', (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    # The pitch: a rounded square with a halfway line and centre circle.
    d.rounded_rectangle([0, 0, size - 1, size - 1], radius=int(200 * s), fill=GREEN)
    d.line([(size / 2, 0), (size / 2, size)], fill=GREEN_LINE, width=max(1, int(18 * s)))
    d.ellipse([size / 2 - 330 * s, size / 2 - 330 * s, size / 2 + 330 * s, size / 2 + 330 * s],
              outline=GREEN_LINE, width=max(1, int(18 * s)))
    # The ball: white, a black pentagon in the middle and five around it.
    cx = cy = size / 2
    r = 300 * s
    d.ellipse([cx - r - 14 * s, cy - r - 14 * s, cx + r + 14 * s, cy + r + 14 * s], fill=INK)
    d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=WHITE)
    up = -math.pi / 2
    centre = regular_polygon(cx, cy, 95 * s, 5, up)
    d.polygon(centre, fill=INK)
    for k in range(5):
        a = up + 2 * math.pi * k / 5
        px, py = cx + 230 * s * math.cos(a), cy + 230 * s * math.sin(a)
        # The seams from the middle pentagon to the outer ones.
        d.line([centre[k], (cx + 175 * s * math.cos(a), cy + 175 * s * math.sin(a))], fill=INK, width=max(1, int(16 * s)))
        d.polygon(regular_polygon(px, py, 78 * s, 5, a + math.pi), fill=INK)
    # Cut the outer pentagons at the ball's edge.
    mask = Image.new('L', (size, size), 0)
    ImageDraw.Draw(mask).ellipse([cx - r, cy - r, cx + r, cy + r], fill=255)
    ball = Image.new('RGBA', (size, size), (0, 0, 0, 0))
    ball.paste(img, (0, 0), mask)
    out = Image.new('RGBA', (size, size), (0, 0, 0, 0))
    base = Image.new('RGBA', (size, size), (0, 0, 0, 0))
    bd = ImageDraw.Draw(base)
    bd.rounded_rectangle([0, 0, size - 1, size - 1], radius=int(200 * s), fill=GREEN)
    bd.line([(size / 2, 0), (size / 2, size)], fill=GREEN_LINE, width=max(1, int(18 * s)))
    bd.ellipse([size / 2 - 330 * s, size / 2 - 330 * s, size / 2 + 330 * s, size / 2 + 330 * s],
               outline=GREEN_LINE, width=max(1, int(18 * s)))
    bd.ellipse([cx - r - 14 * s, cy - r - 14 * s, cx + r + 14 * s, cy + r + 14 * s], fill=INK)
    out.alpha_composite(base)
    out.alpha_composite(ball)
    return out


big = draw(SIZE)
big.resize((256, 256), Image.LANCZOS).save('assets/icon.png')
big.save('assets/icon.ico', sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
print('assets/icon.ico, assets/icon.png')
