#!/usr/bin/env python3
"""A contact sheet of how mod pictures of different shapes are cropped by the window (the owner wants to judge real crops).

    python tools/crop_sheet.py <exe> <outdir> [WxH] [scale]

It draws its own test pictures (a numbered grid, a circle, four coloured corners and the shape's name in the middle; nothing
from the game or from Nexus), stores them as the snapshot's stand-in thumbnails, renders the Explore screen from made-up data with
desmm-ui.exe --snapshot (no window is shown, nothing is captured from the real screen) and cuts the cards' picture boxes out of
the frame. Result: <outdir>/crops.png (originals on top, what the cards show below) and the full frame.
"""
import json
import os
import subprocess
import sys

from PIL import Image, ImageDraw, ImageFont

exe, out = sys.argv[1], sys.argv[2]
size = sys.argv[3] if len(sys.argv) > 3 else "1920x1080"
scale = sys.argv[4] if len(sys.argv) > 4 else "1"
kit = sys.argv[5] if len(sys.argv) > 5 else None
os.makedirs(os.path.join(out, "snapshot-thumbs"), exist_ok=True)

SHAPES = [("16:9", 640, 360), ("4:3", 640, 480), ("1:1", 480, 480), ("9:16 tall", 360, 640), ("21:9 wide", 672, 288), ("3:2", 600, 400), ("tiny 120x68", 120, 68), ("banner 4:1", 800, 200)]
try:
    FONT = ImageFont.truetype("arial.ttf", 34)
except OSError:
    FONT = ImageFont.load_default()


def picture(name, w, h, k):
    im = Image.new("RGB", (w, h))
    px = im.load()
    for y in range(h):
        for x in range(w):
            t = (x / w + y / h) / 2
            px[x, y] = (int(40 + 120 * t), int(60 + 60 * (1 - t)), int(110 + 80 * t))
    d = ImageDraw.Draw(im)
    for gx in range(0, w, max(8, w // 16)):
        d.line([(gx, 0), (gx, h)], fill=(255, 255, 255), width=1)
    for gy in range(0, h, max(8, h // 9)):
        d.line([(0, gy), (w, gy)], fill=(255, 255, 255), width=1)
    r = min(w, h) // 2 - 2
    d.ellipse([w // 2 - r, h // 2 - r, w // 2 + r, h // 2 + r], outline=(255, 230, 120), width=max(2, r // 20))
    c = max(6, min(w, h) // 8)
    for (x, y, col) in ((0, 0, (230, 60, 60)), (w - c, 0, (70, 200, 90)), (0, h - c, (70, 110, 230)), (w - c, h - c, (240, 210, 60))):
        d.rectangle([x, y, x + c, y + c], fill=col)
    f = FONT if min(w, h) > 150 else ImageFont.load_default()
    tw = d.textlength(name, font=f)
    d.rectangle([w / 2 - tw / 2 - 6, h / 2 - 22, w / 2 + tw / 2 + 6, h / 2 + 22], fill=(0, 0, 0))
    d.text((w / 2 - tw / 2, h / 2 - 17), name, fill=(255, 255, 255), font=f)
    return im


for i in range(12):
    name, w, h = SHAPES[i % len(SHAPES)]
    im = picture(name, w, h, i)
    odd = i % 2 == 1   # the fixture asks for .jpeg on odd numbers
    im.save(os.path.join(out, "snapshot-thumbs", "fixture-%d.%s" % (i, "jpg" if odd else "png")), quality=90)
for n in (21, 22, 23):   # the Library's sample mods
    name, w, h = SHAPES[(n * 3) % len(SHAPES)]
    odd = n % 2 == 1
    picture(name, w, h, n).save(os.path.join(out, "snapshot-thumbs", "fixture-%d.%s" % (n, "jpg" if odd else "png")), quality=90)

W, H = size.split("x")
script = os.path.join(out, "crops.txt")
open(script, "w").write("probe .card .img\n")
cmd = [exe, "--snapshot", os.path.join(out, "_unused.png"), "--screen", "explore-nexus", "--size", size, "--scale", scale, "--input-script", script, "--shots", out, "--shot-prefix", "crops"]
if kit:
    cmd += ["--kit-game", kit, "--kit-dir", os.path.join(out, "kit")]
else:
    cmd += ["--kit-dir", os.path.join(out, "kit")]
subprocess.run(cmd, check=True, stdin=subprocess.DEVNULL, capture_output=True)
rows = [json.loads(l) for l in open(os.path.join(out, "crops.jsonl"), encoding="utf-8") if l.strip()]
rects = [p["rect"] for p in rows[1]["probe"]]
frame = Image.open(os.path.join(out, [f for f in os.listdir(out) if f.startswith("crops_01")][0])).convert("RGB")
frame.save(os.path.join(out, "explore-with-pictures.png"))
tiles = [frame.crop((int(r[0]), int(r[1]), int(r[0] + r[2]), int(r[1] + r[3]))) for r in rects if r[2] > 10 and r[0] + r[2] <= frame.width and r[1] + r[3] <= frame.height]
orig = [Image.open(os.path.join(out, "snapshot-thumbs", f)).convert("RGB") for f in sorted(os.listdir(os.path.join(out, "snapshot-thumbs")), key=lambda f: (len(f), f)) if f.startswith("fixture-") and int(f.split("-")[1].split(".")[0]) < len(SHAPES)]
cell = 260
sheet = Image.new("RGB", (cell * 4 + 10 * 5, 60 + 2 * (cell * 2 // 2 + 40) + 40), (24, 22, 20))
d = ImageDraw.Draw(sheet)
d.text((10, 8), "Originals (top) and what the Explore cards show (bottom, picture box cropped: cover, centred)", fill=(230, 220, 200))
y = 36
for k, im in enumerate(orig[:8]):
    t = im.copy()
    t.thumbnail((cell, 150))
    sheet.paste(t, (10 + (k % 4) * (cell + 10), y + (k // 4) * 160))
y2 = y + 2 * 160 + 24
d.text((10, y2 - 18), "As the cards crop them", fill=(230, 220, 200))
for k, t in enumerate(tiles[:8]):
    t = t.copy()
    t.thumbnail((cell, 150))
    sheet.paste(t, (10 + (k % 4) * (cell + 10), y2 + (k // 4) * 160))
sheet = sheet.crop((0, 0, sheet.width, y2 + 2 * 160 + 6))
sheet.save(os.path.join(out, "crops.png"))
print("wrote", os.path.join(out, "crops.png"), len(tiles), "cards")
