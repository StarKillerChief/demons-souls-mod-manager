#!/usr/bin/env python3
"""End-to-end check of the window over the REAL core, on throw-away folders.

    python tools/ui_e2e.py [debug|release]

Builds a fake Soulbrandt folder and a mods folder under C:\\BoletariaWork\\build\\desmm\\e2e (never the player's data),
then drives desmm-ui.exe in snapshot mode with --real and a --do list of actions, and checks what the actions did to the
folders on disk. Each step also leaves a PNG next to the data so the screens can be looked at.
Nothing here starts the game, touches the network or reads anything outside the e2e folder.
"""
import json
import os
import shutil
import subprocess
import sys
import zipfile

BUILD = r"C:\BoletariaWork\build\desmm"
cfg = sys.argv[1] if len(sys.argv) > 1 else "debug"
EXE = os.path.join(BUILD, "Release" if cfg.lower() == "release" else "Debug", "desmm-ui.exe")
ROOT = os.path.join(BUILD, "e2e")
SB = os.path.join(ROOT, "sb")
DATA = os.path.join(ROOT, "data")
MODS = os.path.join(DATA, "mods")
SHOTS = os.path.join(ROOT, "shots")
ART = os.path.join(BUILD, "testdata", "art")

failures = []


def check(cond, what):
    print(("  ok   " if cond else "  FAIL ") + what)
    if not cond:
        failures.append(what)


def put(path, data=b"x"):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data if isinstance(data, bytes) else data.encode("utf-8"))


def order_lines():
    p = os.path.join(MODS, "load_order.txt")
    return open(p, encoding="utf-8").read().splitlines() if os.path.exists(p) else []


def run(name, actions, screen="library", lang="pt-BR", extra=()):
    out = os.path.join(SHOTS, name + ".png")
    cmd = [EXE, "--snapshot", out, "--screen", screen, "--real", "--program", SB, "--data", DATA, "--lang", lang]
    if os.path.isdir(ART):
        cmd += ["--art", ART]
    if actions:
        cmd += ["--do", ",".join(actions)]
    cmd += list(extra)
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
    check(r.returncode == 0 and os.path.exists(out), "%s: rendered (%s)" % (name, (r.stderr or r.stdout).strip().splitlines()[-1:] or ""))
    return r


def main():
    if not os.path.exists(EXE):
        print("build first: tools\\build.bat", cfg)
        return 2
    if os.path.isdir(ROOT):
        shutil.rmtree(ROOT)
    os.makedirs(SHOTS)
    # a fake Soulbrandt 0.2.0 (the program file has another name so a real running game is never mistaken for it)
    put(os.path.join(SB, "setup", "release-info.txt"), "version=0.2.0\nexe=desmm-fake-soulbrandt.exe\n")
    put(os.path.join(SB, "desmm-fake-soulbrandt.exe"), b"MZ")
    # three hand-placed mods
    put(os.path.join(MODS, "HD Menu", "menu", "menu.tpf.dcx"))
    put(os.path.join(MODS, "Flare Fix", "sfx", "frpg_x.ffxbnd.dcx"))
    put(os.path.join(MODS, "Param Tweak", "param", "gameparam", "gameparamna.parambnd.dcx"))
    put(os.path.join(MODS, "Loose Files", "stuff.txt"))
    # archives
    z = os.path.join(ROOT, "New Mod.zip")
    with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED) as f:
        f.writestr("menu/new.tpf.dcx", "new")
    zv = os.path.join(ROOT, "Fog Variants.zip")
    with zipfile.ZipFile(zv, "w", zipfile.ZIP_DEFLATED) as f:
        f.writestr("Option A/menu/a.tpf.dcx", "A")
        f.writestr("Option B/menu/b.tpf.dcx", "B")
    zbad = os.path.join(ROOT, "Not A Zip.zip")
    put(zbad, "this is not a zip")

    print("1. the library reads the real folders")
    run("01-library", [])
    check(os.path.isdir(os.path.join(MODS, "HD Menu")), "hand-placed mods untouched")

    print("2. switches and order")
    run("02-toggle", ["tog|HD Menu"])
    check("on HD Menu" in order_lines(), "tog turns HD Menu on in load_order.txt")
    run("03-move", ["mv|Param Tweak|-1"])
    names = [l.split(" ", 1)[1] for l in order_lines() if l.startswith(("on ", "off "))]
    check(names.index("Param Tweak") < names.index("Loose Files") if "Loose Files" in names else True, "mv moved Param Tweak up")

    print("3. install from file, with a version choice and a bad file")
    run("04-install", ["testinstall|" + z])
    check(os.path.isfile(os.path.join(MODS, "New Mod", "menu", "new.tpf.dcx")), "New Mod installed")
    check("off New Mod" in order_lines(), "a mod from a file lands off")
    run("05-variants-modal", ["testinstall|" + zv], screen="modal-keep")
    check(not os.path.isdir(os.path.join(MODS, "Fog Variants")), "nothing installed before a version is picked")
    run("06-variant-installed", ["testinstall|" + zv, "vpick|1", "vok"])
    check(os.path.isfile(os.path.join(MODS, "Fog Variants", "menu", "b.tpf.dcx")), "Option B installed")
    run("07-variant-switched", ["var|Fog Variants|0", "sel|Fog Variants"])
    check(os.path.isfile(os.path.join(MODS, "Fog Variants", "menu", "a.tpf.dcx")), "switching to Option A re-extracts it")
    run("08-bad-file", ["testinstall|" + zbad])
    check(not os.path.isdir(os.path.join(MODS, "Not A Zip")), "a non-zip installs nothing (the error modal shows)")

    print("4. uninstall and restore points")
    run("09-uninstall", ["rmok|New Mod"])
    check(not os.path.isdir(os.path.join(MODS, "New Mod")), "New Mod uninstalled")
    check(any(n.startswith("New Mod-") for n in os.listdir(os.path.join(DATA, "mods-manager", "trash"))), "its folder is in the trash")
    run("10-restore-list", ["go|restore"])
    run("11-restore-apply", ["go|restore", "rpgo|0", "rpgook|0"])
    # the newest automatic point was made before the uninstall: applying it brings New Mod back
    check(os.path.isdir(os.path.join(MODS, "New Mod")), "restoring the point before the uninstall brings New Mod back")
    run("12-restore-new", ["go|restore", "rpnew", "focus|modal-input", "type| meu ponto", "rpok", "go|restore"])
    pts = os.listdir(os.path.join(DATA, "mods-manager", "restore"))
    check(len(pts) >= 4, "restore points exist (%d)" % len(pts))

    print("5. notes, colours, groups")
    run("13-notes", ["sel|HD Menu", "stab|notes", "focus|note-input", "type|ligar com a traducao", "key|Escape", "color|#c9a45c", "group|Visual"])
    st = json.load(open(os.path.join(DATA, "mods-manager", "state.json"), encoding="utf-8"))
    rec = st["mods"].get("HD Menu", {})
    check("ligar com a traducao" in rec.get("note", ""), "the note is saved in state.json")
    check(rec.get("color") == "#c9a45c", "the colour is saved")
    check(rec.get("group") == "Visual", "the group is saved")

    print("6. keyboard navigation and the report")
    run("14-keyboard", ["key|Down", "key|Down", "key|Down"])
    rep = os.path.join(ROOT, "report.zip")
    run("15-report", ["testreport|" + rep])
    check(os.path.isfile(rep), "the report .zip is written")
    if os.path.isfile(rep):
        names = zipfile.ZipFile(rep).namelist()
        check("mods.txt" in names and "report.txt" in names, "report holds mods.txt and report.txt (%s)" % ", ".join(names))
        body = zipfile.ZipFile(rep).read("report.txt").decode("utf-8")
        check(os.environ.get("USERPROFILE", "\x00") not in body, "the report does not carry the user profile path")

    print("7. English")
    run("16-english", [], lang="en")

    print("8. drag to reorder (the drop a finished drag makes) and the first-run screens")
    before = [l.split(" ", 1)[1] for l in order_lines() if l.startswith(("on ", "off "))]
    run("17-dropat", ["dropat|" + before[-1] + "|0"])
    after = [l.split(" ", 1)[1] for l in order_lines() if l.startswith(("on ", "off "))]
    check(after[0] == before[-1] and after[1:] == before[:-1], "dropping the last mod at index 0 puts it first")
    run("18-setup", [], screen="setup")
    run("19-setup-continue", ["setup_continue"], screen="setup")

    print("9. the game is open: changes wait, then apply")
    fake = os.path.join(SB, "desmm-fake-soulbrandt.exe")
    shutil.copyfile(os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "System32", "PING.EXE"), fake)
    proc = subprocess.Popen([fake, "-n", "40", "127.0.0.1"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    try:
        import time
        time.sleep(1.0)
        order_before = order_lines()
        run("20-game-open-toggle", ["tog|Flare Fix"])
        check(order_lines() == order_before, "while the game runs, load_order.txt is not touched")
        st = json.load(open(os.path.join(DATA, "mods-manager", "state.json"), encoding="utf-8"))
        check(bool(st.get("pending_order")), "the change is queued in state.json")
    finally:
        proc.kill()
        proc.wait()
    time.sleep(0.5)
    run("21-game-closed", [])
    check("on Flare Fix" in order_lines(), "after the game closes, the queued change is applied")

    print("10. Play starts the program from its own folder")
    fake_src = os.path.join(BUILD, "Release" if cfg.lower() == "release" else "Debug", "desmm_fake_soulbrandt.exe")
    shutil.copyfile(fake_src, fake)
    run("22-play", ["play"])
    time.sleep(0.8)
    marker = os.path.join(SB, "launched.txt")
    check(os.path.isfile(marker), "Play started the program")
    if os.path.isfile(marker):
        check(os.path.normcase(open(marker).read().strip()) == os.path.normcase(SB), "...with the Soulbrandt folder as its working directory")

    print()
    if failures:
        print("%d check(s) FAILED" % len(failures))
        return 1
    print("all checks passed; screens in", SHOTS)
    return 0


if __name__ == "__main__":
    sys.exit(main())
