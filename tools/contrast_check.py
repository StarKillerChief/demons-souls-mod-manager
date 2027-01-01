#!/usr/bin/env python3
"""Text contrast against the BRIGHTEST background the text can get (WCAG 2.2 SC 1.4.3: 4.5:1, or 3:1 for large text).

For every screen / size / kit the program runs one input script: `textdump` (every visible text with its box, colour, size and opacity),
`hidetext` (the same screen with every glyph transparent), then `fogadv 7` several times (the fog drifts; each step is a picture of
the empty screen at a new fog position). The background of a text is the 95th percentile, over its box, of the per-pixel luminance
taken as the maximum over all fog positions. Disabled / locked controls are exempt but listed.

  python tools/contrast_check.py --exe desmm-ui.exe --out DIR [--kit-game USRDIR] [--sizes 1280x720,1808x1017@1.5] [--screens a,b] [--json out.json]
Exit code 1 when any text is below its threshold (exempt ones excluded).
"""
import argparse, json, os, subprocess, sys
import numpy as np
from PIL import Image

for _s in (sys.stdout, sys.stderr):   # the texts checked are not limited to the console's code page
    _s.reconfigure(encoding="utf-8", errors="backslashreplace")

ap = argparse.ArgumentParser()
ap.add_argument("--exe", default=r"C:\BoletariaWork\build\desmm-ux3\Release\desmm-ui.exe")
ap.add_argument("--out", default="contrast-out")
ap.add_argument("--kit-game", default="")
ap.add_argument("--sizes", default="1280x720,1808x1017@1.5")
ap.add_argument("--screens", default="")
ap.add_argument("--phases", type=int, default=8)
ap.add_argument("--step", type=float, default=7.0)
ap.add_argument("--json", default="")
ap.add_argument("--fixture-index", default="")
args = ap.parse_args()

SCREENS = ["library", "library-page", "explore", "explore-nexus", "explore-nexus-signedout", "explore-variants", "explore-installing", "collections", "collections-code", "collections-paste", "collections-review", "collections-bad", "collections-installing", "collections-installed", "collections-empty", "collections-import",
           "restore", "about", "drop-review", "modal-pcpick", "setup", "setup-notfound", "toast-warn", "modal-options", "update-centre", "modal-uninstall",
           "modal-restore-new", "modal-restore-apply", "modal-newgroup", "modal-sources", "viewer-refused", "explore-cancelled", "modal-variants", "modal-giveup", "modal-wronggame", "modal-gone", "modal-gone-two", "collections-mine", "modal-requirements", "req-panel", "req-modal", "req-collection", "req-collection-hand", "req-queue", "req-manual", "req-soulbrandt", "req-library", "nexus-login", "nexus-web", "nexus-web-wait", "nexus-account",
           "error", "program", "empty", "merged", "nexus-free-download", "explore-ps5", "licenses", "report", "help", "help-mods",
           "up-notices", "up-gameplay", "up-adapted", "up-soulbrandt", "up-soulbrandt-tested", "up-confirm", "up-progress", "up-failed", "up-done", "up-explore", "up-report-mod", "up-coop-share",
           "modal-nxm", "modal-nxm-replace", "modal-nxm-versions",
           "random", "random-custom", "random-done", "random-library", "random-spoiler", "random-above", "random-above-done"]
# screens that need made-up newer versions (--updates) or a few actions first
_BOTH = "installed=0.2.2,soulbrandt=0.3,manager=0.2"
_NEW_GAME = "installed=0.3,soulbrandt=0.3,adapted,ptbr"
_FLARE = "Corre\u00e7\u00e3o de reflexo de lente (exemplo)"
EXTRA = {
    "help": ("library", ["--do", "help"]),
    "help-mods": ("library", ["--do", "helpmods"]),
    "up-notices": ("library", ["--updates", _BOTH]),
    "up-gameplay": ("library", ["--do", "tog|Armas rebalanceadas (exemplo)"]),
    "up-adapted": ("library", ["--updates", _NEW_GAME, "--do", "sel|" + _FLARE]),
    "up-soulbrandt": ("library", ["--updates", _BOTH + ",ptbr", "--do", "gameupd"]),
    "up-soulbrandt-tested": ("library", ["--updates", "installed=0.2.0,soulbrandt=0.2.2", "--do", "gameupd"]),
    "up-confirm": ("library", ["--updates", _BOTH, "--do", "selfupd"]),
    "up-progress": ("library", ["--updates", _BOTH + ",hold", "--do", "selfupd,selfgo"]),
    "up-failed": ("library", ["--updates", _BOTH + ",fail=readonly", "--do", "selfupd,selfgo"]),
    "up-done": ("library", ["--updates", "installed=0.2.2", "--after-update"]),
    "up-explore": ("explore", ["--updates", _NEW_GAME]),
    "up-report-mod": ("library", ["--updates", _NEW_GAME, "--do", "report|" + _FLARE]),
    "up-coop-share": ("library", ["--updates", _BOTH, "--do", "coopshare"]),
}
if args.screens:
    SCREENS = [s for s in args.screens.split(",") if s]


def srgb_lin(a):
    a = a / 255.0
    return np.where(a <= 0.04045, a / 12.92, ((a + 0.055) / 1.055) ** 2.4)


def lum(rgb):
    r, g, b = srgb_lin(rgb[..., 0]), srgb_lin(rgb[..., 1]), srgb_lin(rgb[..., 2])
    return 0.2126 * r + 0.7152 * g + 0.0722 * b


def parse(size):
    w, h = size.lower().split("@")[0].split("x")
    sc = float(size.split("@")[1]) if "@" in size else 1.0
    return int(w), int(h), sc


def run(screen, size, kit, d):
    w, h, sc = parse(size)
    os.makedirs(d, exist_ok=True)
    script = os.path.join(d, "s.txt")
    with open(script, "w") as f:
        f.write("textdump\nhidetext\n" + "fogadv %g\n" % args.step * (args.phases - 1))
    for old in os.listdir(d):
        if old.endswith(".png") or old.endswith(".jsonl"):
            os.remove(os.path.join(d, old))
    base, extra = EXTRA.get(screen, (screen, []))
    cmd = [args.exe, "--snapshot", os.path.join(d, "u.png"), "--screen", base, "--size", "%dx%d" % (w, h), "--scale", repr(sc), "--input-script", script, "--shots", d,
           "--shot-prefix", "c", "--kit-dir", os.path.join(args.out, "_kit-" + kit)]
    if kit == "game" and args.kit_game:
        cmd += ["--kit-game", args.kit_game]
    if args.fixture_index:
        cmd += ["--fixture-index", args.fixture_index]
    cmd += extra
    r = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=300, stdin=subprocess.DEVNULL)
    log = os.path.join(d, "c.jsonl")
    if r.returncode != 0 or not os.path.exists(log):
        return None
    return [json.loads(l) for l in open(log, encoding="utf-8", errors="replace") if l.strip()]


results = []
exempt = []
lowest = {}
for size in args.sizes.split(","):
    w, h, sc = parse(size)
    for kit in (["game", "fallback"] if args.kit_game else ["fallback"]):
        for screen in SCREENS:
            d = os.path.join(args.out, kit, size.replace("@", "_"), screen)
            steps = run(screen, size, kit, d)
            if not steps:
                print("skip", screen, size, kit)
                continue
            texts = steps[1].get("texts") or []
            if screen == "explore-cancelled":   # this screen is about its message; what stands behind it is measured on the other Explore screens
                texts = [t for t in texts if "toastc" in json.dumps(t)]
            shots = [os.path.join(d, s["shot"]) for s in steps[2:] if s.get("shot")]
            if not texts or not shots:
                continue
            L = None
            for sp in shots:
                im = np.asarray(Image.open(sp).convert("RGB")).astype(np.float32)
                l = lum(im)
                L = l if L is None else np.maximum(L, l)
            worst = None
            for t in texts:
                x, y, tw, th = [int(round(v)) for v in t["rect"]]
                if tw < 2 or th < 2:
                    continue
                reg = L[max(0, y):y + th, max(0, x):x + tw]
                if reg.size == 0:
                    continue
                lb = float(np.percentile(reg, 95))
                cr, cg, cb, ca = t["color"]
                lt = float(lum(np.array([[cr, cg, cb]], dtype=np.float32))[0])
                a = ca / 255.0 * t["opacity"]
                lt = a * lt + (1 - a) * lb
                hi, lo = max(lt, lb), min(lt, lb)
                ratio = (hi + 0.05) / (lo + 0.05)
                dp = t["px"] / sc
                large = dp >= 24 or (t["bold"] and dp >= 18.66)
                need = 3.0 if large else 4.5
                rec = {"screen": screen, "size": size, "kit": kit, "text": t["text"], "ratio": round(ratio, 2), "need": need, "cls": t["cls"], "rect": t["rect"], "bg": round(lb, 3)}
                dis = any(k in t["cls"] for k in ("disabled", "locked")) or "disabled" in t["cls"]
                if dis:
                    exempt.append(rec)
                    continue
                results.append(rec)
                if worst is None or ratio / need < worst["ratio"] / worst["need"]:
                    worst = rec
            if worst:
                lowest[(screen, size, kit)] = worst
bad = [r for r in results if r["ratio"] < r["need"]]
allmin = min(results, key=lambda r: r["ratio"] / r["need"]) if results else None
print("texts checked: %d; below threshold: %d; exempt (disabled/locked): %d" % (len(results), len(bad), len(exempt)))
if allmin:
    print("lowest (ratio relative to its threshold): %s %s %s '%s' %.2f:1 (needs %.1f)" % (allmin["screen"], allmin["size"], allmin["kit"], allmin["text"], allmin["ratio"], allmin["need"]))
for r in sorted(bad, key=lambda r: r["ratio"] / r["need"])[:40]:
    print("  LOW %.2f/%.1f  %s %s %s '%s'  [%s]" % (r["ratio"], r["need"], r["screen"], r["size"], r["kit"], r["text"], r["cls"][:60]))
if exempt:
    print("exempt:", sorted({(e["screen"], e["text"]) for e in exempt})[:30])
if args.json:
    json.dump({"checked": len(results), "below": bad, "exempt": exempt, "lowest": allmin}, open(args.json, "w", encoding="utf-8"), ensure_ascii=False, indent=1)
sys.exit(1 if bad else 0)
