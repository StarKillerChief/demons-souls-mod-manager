"""Compares the C++ image operations of the header-art port (tests/art_dev.exe) with Pillow on SYNTHETIC images.

    python tools/art_compare.py <path to desmm_art_dev.exe>

Needs Pillow (any version >= 9; the launcher's pack carries 12). Uses no game data: the inputs are made here from a fixed
pseudo random sequence. For every operation the port uses (grey conversion, median 11, max 3, Gaussian blur at the radii
the cleaner uses, DXT1 decode) it prints the number of differing bytes; the exit code is 1 if any differ.
"""
import io
import os
import struct
import subprocess
import sys
import tempfile

from PIL import Image, ImageFilter

EXE = sys.argv[1]


def lcg(seed):
    s = seed
    while True:
        s = (s * 1103515245 + 12345) & 0x7FFFFFFF
        yield (s >> 16) & 0xFF


def noise(w, h, ch, seed=1, smooth=0):
    g = lcg(seed)
    data = bytes(next(g) for _ in range(w * h * ch))
    im = Image.frombytes('L' if ch == 1 else 'RGB', (w, h), data)
    if smooth:
        # something with structure, not only noise: blurred noise plus a few hard edges
        im = im.filter(ImageFilter.GaussianBlur(smooth))
        px = im.load()
        for x in range(w // 3, min(w, w // 3 + 7)):
            for y in range(h):
                px[x, y] = (255,) * ch if ch > 1 else 255
    return im


def run(*args):
    subprocess.run([EXE] + [str(a) for a in args], check=True)


bad = 0


def compare(name, mine, ref):
    global bad
    n = sum(1 for a, b in zip(mine, ref) if a != b) + abs(len(mine) - len(ref))
    mx = max([abs(a - b) for a, b in zip(mine, ref)] or [0])
    print('%-34s %7d of %7d bytes differ (max %d)' % (name, n, len(ref), mx))
    if n:
        bad += 1


with tempfile.TemporaryDirectory() as tmp:
    def p(n):
        return os.path.join(tmp, n)

    # grey conversion
    rgb = noise(97, 61, 3, seed=7)
    open(p('rgb.raw'), 'wb').write(rgb.tobytes())
    run('gray', p('rgb.raw'), 97, 61, p('out.raw'))
    compare('convert("L")', open(p('out.raw'), 'rb').read(), rgb.convert('L').tobytes())

    # rank filters, on noise and on structured data, including the border
    for label, im in (('noise', noise(120, 90, 1, seed=3)), ('structured', noise(120, 90, 1, seed=5, smooth=2))):
        open(p('g.raw'), 'wb').write(im.tobytes())
        run('median', 11, p('g.raw'), 120, 90, p('out.raw'))
        compare('MedianFilter(11) ' + label, open(p('out.raw'), 'rb').read(), im.filter(ImageFilter.MedianFilter(11)).tobytes())
        run('max3', p('g.raw'), 120, 90, p('out.raw'))
        compare('MaxFilter(3) ' + label, open(p('out.raw'), 'rb').read(), im.filter(ImageFilter.MaxFilter(3)).tobytes())

    # Gaussian blur: the radii the cleaner uses, on grey and RGB, noise and structure
    for radius in (0.8, 1, 2, 3, 4, 8, 16, 32):
        for ch in (1, 3):
            im = noise(150, 120, ch, seed=11 + ch, smooth=1)
            open(p('b.raw'), 'wb').write(im.tobytes())
            run('blur', radius, p('b.raw'), 150, 120, ch, p('out.raw'))
            compare('GaussianBlur(%s) %s' % (radius, 'L' if ch == 1 else 'RGB'), open(p('out.raw'), 'rb').read(), im.filter(ImageFilter.GaussianBlur(radius)).tobytes())

    # Gaussian blur on a picture smaller than the box (the cleaner blurs strips about 50 rows high with radius 32)
    for radius in (16, 32):
        for (bw, bh) in ((200, 54), (30, 120), (9, 7)):
            im = noise(bw, bh, 3, seed=21, smooth=1)
            open(p('b.raw'), 'wb').write(im.tobytes())
            run('blur', radius, p('b.raw'), bw, bh, 3, p('out.raw'))
            compare('GaussianBlur(%s) small %dx%d' % (radius, bw, bh), open(p('out.raw'), 'rb').read(), im.filter(ImageFilter.GaussianBlur(radius)).tobytes())

    # DXT1: random blocks (both the 4 colour and the 3 colour modes), decoded by Pillow's DDS reader
    w = h = 64
    g = lcg(99)
    blocks = bytes(next(g) for _ in range((w // 4) * (h // 4) * 8))
    hdr = b'DDS ' + struct.pack('<7I', 124, 0x81007, h, w, len(blocks), 0, 0) + b'\0' * 44
    hdr += struct.pack('<2I4s5I', 32, 4, b'DXT1', 0, 0, 0, 0, 0) + struct.pack('<5I', 0x1000, 0, 0, 0, 0)
    ref = Image.open(io.BytesIO(hdr + blocks)).convert('RGB')
    open(p('blocks.bin'), 'wb').write(blocks)
    run('dxt1', p('blocks.bin'), w, h, p('out.raw'))
    compare('DXT1 decode (random blocks)', open(p('out.raw'), 'rb').read(), ref.tobytes())

print('ALL EQUAL' if not bad else '%d operation(s) differ' % bad)
sys.exit(1 if bad else 0)
