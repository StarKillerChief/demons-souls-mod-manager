#!/usr/bin/env python3
"""Every name in every list is really drawn.

    python tools/names_check.py --exe desmm-ui.exe --out DIR [--only library,drop-review] [--sizes 1180x780]

RmlUi draws no text placed directly in a flex box, so a name can be in the document and not on the screen; contrast and
label checks cannot see what is never drawn. For every screen (made-up data, snapshot mode: no window, nothing of the
player's) in PT-BR and EN the program walks its own document (the `textcheck` script verb) and fails on text directly in a
flex box, an empty name element or a name with no room.
"""
import argparse
import json
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

ap = argparse.ArgumentParser()
ap.add_argument("--exe", required=True)
ap.add_argument("--out", required=True)
ap.add_argument("--only", default="")
ap.add_argument("--assets", default="", help="another assets folder (to see the check fail on a broken stylesheet)")
ap.add_argument("--sizes", default="1920x1080,1060x680,1808x1017@1.5")
args = ap.parse_args()

# the screens and their preparation steps are the contrast check's, so a screen added there is looked at here too
src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "contrast_check.py"), encoding="utf-8").read()
ns = {}
exec(src[src.index("SCREENS = ["):src.index("if args.screens:")], ns)
SCREENS = {s: ns["EXTRA"].get(s, (s, [])) for s in ns["SCREENS"]}
for s in ("modal-pcpick", "drop", "files", "found", "firstdone", "install-progress", "modal-unverified", "notes", "program-detail", "updates", "variants",
          "nexus-link", "nexus-site-manual", "explore-despatcher", "explore-nexus-files", "explore-github-soon", "setup-art"):
    SCREENS.setdefault(s, (s, []))
SCREENS["his-library"] = ("his-library", [])
SCREENS["his-explore"] = ("his-explore", [])
SCREENS["his-restore"] = ("his-restore", [])
SCREENS["setup-pick"] = ("setup-notfound", ["--do", "setup_pick"])


def run(job):
    name, lang, size = job
    screen, extra = SCREENS[name]
    dims, _, scale = size.partition("@")
    d = os.path.join(args.out, name)
    os.makedirs(d, exist_ok=True)
    tag = "%s_%s" % (lang, size.replace("@", "_"))
    script = os.path.join(d, tag + ".txt")
    with open(script, "w") as f:
        f.write("textcheck\n")
    cmd = [args.exe, "--snapshot", os.path.join(d, tag + ".png"), "--screen", screen, "--size", dims, "--scale", scale or "1", "--lang", lang,
           "--input-script", script, "--shots", d, "--shot-prefix", tag, "--kit-dir", os.path.join(args.out, "_kit")] + extra + (["--assets", args.assets] if args.assets else [])
    r = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=120, stdin=subprocess.DEVNULL)
    log = os.path.join(d, tag + ".jsonl")
    if r.returncode != 0 or not os.path.exists(log):
        return job, 0, ["did not run: " + (r.stderr or r.stdout)[-200:]]
    steps = [json.loads(line) for line in open(log, encoding="utf-8", errors="replace") if line.strip()]
    step = next((s for s in steps if "undrawn" in s), None)
    if step is None:
        return job, 0, ["no answer from the program"]
    return job, step["names"], step["undrawn"]


only = [s for s in args.only.split(",") if s]
jobs = [(n, lang, size) for n in SCREENS if not only or n in only for lang in ("pt-BR", "en") for size in args.sizes.split(",")]
failed = counted = 0
with ThreadPoolExecutor(3) as pool:
    for (name, lang, size), n, bad in pool.map(run, jobs):
        counted += n
        if bad:
            failed += 1
            print("FAIL %s %s %s: %d problems" % (name, lang, size, len(bad)))
            for line in bad[:4]:
                print("     " + line.encode("ascii", "replace").decode())
print("\n%d pictures, %d names looked at, %d pictures with problems" % (len(jobs), counted, failed))
sys.exit(1 if failed or not counted else 0)
