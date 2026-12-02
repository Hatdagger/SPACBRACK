"""Launcher icons: a T brick in SPACBRACK colours on the night background."""
import os, sys
from PIL import Image, ImageDraw
res = sys.argv[1]
SIZES = {'mdpi': 48, 'hdpi': 72, 'xhdpi': 96, 'xxhdpi': 144, 'xxxhdpi': 192}
base = Image.new('RGB', (192, 192), (14, 12, 26))
d = ImageDraw.Draw(base)
for k in range(8):                       # racing stripes
    d.rectangle((0, 150 + k * 3, 191, 151 + k * 3), fill=[(255, 178, 30), (255, 90, 60), (230, 40, 120), (47, 224, 255)][k % 4])
cells = [(1, 0), (0, 1), (1, 1), (2, 1)]
for cx, cy in cells:
    x, y = 36 + cx * 40, 40 + cy * 40
    d.rectangle((x, y, x + 39, y + 39), fill=(150, 70, 230))
    d.rectangle((x, y, x + 39, y + 5), fill=(205, 150, 255))
    d.rectangle((x, y, x + 5, y + 39), fill=(205, 150, 255))
    d.rectangle((x, y + 34, x + 39, y + 39), fill=(80, 30, 130))
    d.rectangle((x + 34, y, x + 39, y + 39), fill=(80, 30, 130))
for name, s in SIZES.items():
    p = os.path.join(res, 'mipmap-' + name)
    os.makedirs(p, exist_ok=True)
    base.resize((s, s), Image.NEAREST).save(os.path.join(p, 'ic_launcher.png'))
