#!/usr/bin/env python3
"""No label ever breaks inside or touches another one.

    python tools/tag_check.py --exe desmm-ui.exe --out DIR [--only library,explore]

Draws the screens that carry labels (made-up data, snapshot mode: no window, nothing of the player's) in EN and PT-BR at
the narrow, 720 and 1808 widths, each at 100 %, 150 % and 200 % scaling, asks the program for every visible label's box
and number of text lines, and fails on: a label with more than one line, two labels of the same row, card or panel that
overlap or are closer than 4 layout pixels, or a label running into a mod's name or its on/off box. A picture of each
screen is kept in DIR.
"""
import argparse
import json
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

ap = argparse.ArgumentParser()
ap.add_argument("--exe", required=True)
ap.add_argument("--out", required=True)
ap.add_argument("--only", default="")
args = ap.parse_args()

SIZES = [(w, h, s) for w, h in ((1060, 680), (1280, 720), (1808, 1017)) for s in (1.0, 1.5, 2.0)]
LABELS = "installed=0.3,labels"
SCREENS = {   # name: (--screen, extra arguments)
    "library": ("library", ["--updates", LABELS]),
    "library-offline-details": ("library", ["--updates", LABELS, "--do", "sel|Better Archstones"]),
    "explore": ("explore", []),
    "explore-nexus": ("explore-nexus", []),
    "explore-nexus-files": ("explore-nexus-files", []),
    "explore-variants": ("explore-variants", []),
    "collections-review": ("collections-review", []),
    "restore": ("restore", []),
    "merged": ("merged", []),
    "update-centre": ("update-centre", []),
}


def run(job):
    name, lang, (w, h, scale) = job
    screen, extra = SCREENS[name]
    d = os.path.join(args.out, name)
    os.makedirs(d, exist_ok=True)
    tag = "%s_%dx%d@%g" % (lang, w, h, scale)
    script = os.path.join(d, tag + ".txt")
    with open(script, "w") as f:
        f.write("tagcheck\n")
    # the window is w x h times the scale, so the layout keeps the same width at every scaling
    cmd = [args.exe, "--snapshot", os.path.join(d, "unused_%s.png" % tag), "--screen", screen, "--size", "%dx%d" % (round(w * scale), round(h * scale)), "--scale", repr(scale),
           "--lang", lang, "--input-script", script, "--shots", d, "--shot-prefix", tag, "--kit-dir", os.path.join(args.out, "_kit")] + extra
    r = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=120, stdin=subprocess.DEVNULL)
    log = os.path.join(d, tag + ".jsonl")
    if r.returncode != 0 or not os.path.exists(log):
        return job, 0, ["did not run: " + (r.stderr or r.stdout)[-200:]]
    steps = [json.loads(line) for line in open(log, encoding="utf-8", errors="replace") if line.strip()]
    tags = next((s["tags"] for s in steps if "tags" in s), [])
    bad = []
    gap = 4 * scale
    labels = [t for t in tags if set(t["cls"].split()) & {"tag", "net", "rsrc", "vr", "feat", "src"}]
    for t in labels:
        if t["lines"] > 1 and t["cls"] != "vr":   # the variation is a sentence, not a tag: it may wrap
            bad.append("two lines: %s" % t["text"])
    for i, a in enumerate(labels):
        for b in [x for x in tags if x is not a]:
            if a["group"] != b["group"] or (b in labels and labels.index(b) < i):
                continue
            dx = max(b["x"] - (a["x"] + a["w"]), a["x"] - (b["x"] + b["w"]))
            dy = max(b["y"] - (a["y"] + a["h"]), a["y"] - (b["y"] + b["h"]))
            # beside each other they need the horizontal gap, on different lines the vertical one; the name and the text
            # beside it share a line box, so there only the sideways gap counts
            if {a["cls"], b["cls"]} == {"nm", "rsrc"} and dy > -0.6:
                continue
            if dx < gap - 0.6 and dy < gap - 0.6:
                bad.append("touching: %s | %s (dx %.1f dy %.1f)" % (a["text"], b["text"], dx, dy))
    return job, len(labels), bad


only = [s for s in args.only.split(",") if s]
jobs = [(n, lang, size) for n in SCREENS if not only or n in only for lang in ("pt-BR", "en") for size in SIZES]
failed = 0
counted = 0
with ThreadPoolExecutor(2) as pool:
    for (name, lang, (w, h, scale)), n, bad in pool.map(run, jobs):
        counted += n
        if bad:
            failed += 1
            print("FAIL %s %s %dx%d@%g: %d problems" % (name, lang, w, h, scale, len(bad)))
            for line in bad[:6]:
                print("     " + line.encode("ascii", "replace").decode())
print("\n%d pictures, %d labels looked at, %d pictures with problems" % (len(jobs), counted, failed))
sys.exit(1 if failed or not counted else 0)
