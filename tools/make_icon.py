#!/usr/bin/env python3
"""Draws package/icons/icon.png: the arch of bricks, lit part of the way. Needs Pillow."""
import math, os
from PIL import Image, ImageDraw
S, K = 256, 4
im = Image.new("RGBA", (S * K, S * K), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
d.rounded_rectangle((0, 0, S * K - 1, S * K - 1), 44 * K, fill=(132, 51, 15, 255))
c, n, r0, r1 = S * K / 2, 11, 56 * K, 104 * K
def at(r, a): return c + r * math.cos(a), c + 10 * K + r * math.sin(a)
for i in range(n):
    step, a = math.radians(270) / n, math.radians(135) + math.radians(270) / n * i
    g0, g1 = 2.6 * K / r0, 2.6 * K / r1
    out = [at(r1, a + g1 + (step - 2 * g1) * t / 12) for t in range(13)]
    inn = [at(r0, a + g0 + (step - 2 * g0) * t / 12) for t in range(12, -1, -1)]
    d.polygon(out + inn, fill=(255, 224, 138, 255) if i < 7 else (166, 92, 58, 255))
im.resize((S, S), Image.LANCZOS).save(os.path.join(os.path.dirname(__file__), "..", "package", "icons", "icon.png"))
