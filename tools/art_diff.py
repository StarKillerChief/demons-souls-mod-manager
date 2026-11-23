"""Compares two folders of PNGs (the C++ extraction against the Python launcher's output) pixel by pixel.

    python tools/art_diff.py <folder A> <folder B> [name ...]

Needs Pillow. Prints, per file: size, the number of differing pixels, the largest difference in any channel, the mean
difference, and the bounding box of the differences. Reads only; the folders are whatever you pass.
"""
import os
import sys

from PIL import Image, ImageChops

a_dir, b_dir = sys.argv[1], sys.argv[2]
names = sys.argv[3:] or sorted(n for n in os.listdir(a_dir) if n.lower().endswith('.png'))
total_bad = 0
for n in names:
    a, b = Image.open(os.path.join(a_dir, n)), Image.open(os.path.join(b_dir, n))
    if a.size != b.size or a.mode != b.mode:
        print('%-10s DIFFERENT SHAPE %s %s vs %s %s' % (n, a.size, a.mode, b.size, b.mode))
        total_bad += 1
        continue
    d = ImageChops.difference(a, b)
    bbox = d.getbbox()
    if not bbox:
        print('%-10s %s identical' % (n, a.size))
        continue
    g = d.convert('L') if d.mode != 'L' else d
    hist = g.histogram()
    differing = sum(hist[1:])
    mx = max(i for i, v in enumerate(hist) if v)
    mean = sum(i * v for i, v in enumerate(hist)) / (a.size[0] * a.size[1])
    print('%-10s %s %7d px differ (%.3f%%), max %3d, mean over image %.4f, in %s' % (n, a.size, differing, 100.0 * differing / (a.size[0] * a.size[1]), mx, mean, bbox))
    total_bad += 1
print('IDENTICAL' if not total_bad else '%d file(s) differ' % total_bad)
