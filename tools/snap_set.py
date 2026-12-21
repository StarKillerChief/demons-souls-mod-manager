#!/usr/bin/env python3
"""Renders a set of screens of the window off screen (fixture data only) at several sizes, with the player's game kit and with the look-alike.

    python tools/snap_set.py --out DIR [--kit-game USRDIR] [--sizes 1280x720,1920x1080] [--screens a,b,c] [--no-fallback]

Only desmm-ui.exe --snapshot is used (no window is ever shown, no network, nothing real is read). The game kit pictures
carry the player's game art: keep the output folder out of the repository.
"""
import argparse, os, subprocess, sys

BUILD = r"C:\BoletariaWork\build\desmm"
ap = argparse.ArgumentParser()
ap.add_argument("--exe", default=os.path.join(BUILD, "Release", "desmm-ui.exe"))
ap.add_argument("--out", required=True)
ap.add_argument("--kit-game", default="")
ap.add_argument("--sizes", default="1280x720,1920x1080")
ap.add_argument("--screens", default="library,library-page,program-detail,explore-nexus,explore-despatcher,explore-ps5,nexus-login,nexus-account,error,error-403,about,modal-uninstall,empty,setup,collections,restore,drop,explore")
ap.add_argument("--no-fallback", action="store_true")
a = ap.parse_args()
os.makedirs(a.out, exist_ok=True)
modes = []
if a.kit_game and os.path.isdir(a.kit_game): modes.append(("game", ["--kit-game", a.kit_game, "--kit-dir", os.path.join(a.out, "_kit-game")]))
if not a.no_fallback: modes.append(("fallback", ["--kit-dir", os.path.join(a.out, "_kit-fallback")]))
bad = 0
for size in a.sizes.split(","):
    for screen in a.screens.split(","):
        for tag, extra in modes:
            png = os.path.join(a.out, "%s-%s-%s.png" % (screen, size, tag))
            r = subprocess.run([a.exe, "--snapshot", png, "--screen", screen, "--size", size] + extra, capture_output=True, text=True, timeout=120, stdin=subprocess.DEVNULL)
            if r.returncode != 0 or not os.path.isfile(png):
                bad += 1
                print("FAIL", screen, size, tag, r.returncode, (r.stderr or "")[:200])
print("done, %d failed" % bad)
sys.exit(1 if bad else 0)
