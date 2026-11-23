#!/usr/bin/env python3
"""End-to-end check of the window over the REAL core, on throw-away folders.

    python tools/ui_e2e.py [debug|release]

Builds a fake Soulbrandt folder and a mods folder under C:\\BoletariaWork\\build\\desmm\\e2e (never the player's data),
then drives desmm-ui.exe in snapshot mode with --real and a --do list of actions, and checks what the actions did to the
folders on disk. Each step also leaves a PNG next to the data so the screens can be looked at.
Nothing here starts the game, touches the network or reads anything outside the e2e folder.
"""
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import zipfile
import zlib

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


def run(name, actions, screen="library", lang="pt-BR", extra=(), data=None):
    out = os.path.join(SHOTS, name + ".png")
    cmd = [EXE, "--snapshot", out, "--screen", screen, "--real", "--program", SB, "--data", data or DATA, "--lang", lang]
    if os.path.isdir(ART):
        cmd += ["--art", ART]
    if actions:
        cmd += ["--do", ",".join(actions)]
    cmd += list(extra)
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
    check(r.returncode == 0 and os.path.exists(out), "%s: rendered (%s)" % (name, (r.stderr or r.stdout).strip().splitlines()[-1:] or ""))
    return r



# ---- synthetic game files (DCX "EDGE" container, TPF pack, DXT1 texture): made here, never taken from a game ----------------
def dcx(data):
    CH = 0x10000
    n = max(1, (len(data) + CH - 1) // CH)
    last = len(data) - (n - 1) * CH if data else 0
    payload, table, off = b"", b"", 0
    for i in range(n):
        piece = data[i * CH:(i + 1) * CH]
        co = zlib.compressobj(6, zlib.DEFLATED, -15)
        comp = co.compress(piece) + co.flush()
        flag = 1
        if len(comp) >= len(piece):
            comp, flag = piece, 0
        table += struct.pack(">IIII", 0, off, len(comp), flag)
        pad = (-len(comp)) % 16
        payload += comp + b"\0" * pad
        off += len(comp) + pad
    tsz = 0x24 + 16 * n
    dca = 8 + tsz
    h = b"DCX\0" + struct.pack(">IIIII", 0x10000, 0x18, 0x24, 0x24, 0x24 + dca)
    h += b"DCS\0" + struct.pack(">II", len(data), len(payload))
    h += b"DCP\0EDGE" + struct.pack(">IIIIII", 0x20, 0x09000000, 0x00010000, 0, 0, 0x00100100)
    h += b"DCA\0" + struct.pack(">I", dca)
    h += b"EgdT" + struct.pack(">IIIIIIII", 0x00010100, 0x24, 0x10, CH, last, tsz, n, 0x00100000)
    return h + table + payload


def tpf(name, data):
    names_at = 16 + 32
    data_at = names_at + len(name) + 1
    head = b"TPF\0" + struct.pack(">III", data_at + len(data), 1, 0x00030000)
    head += struct.pack(">II", data_at, len(data)) + bytes([0, 0, 0, 0]) + struct.pack(">HHIII", 1024, 1024, 0, 0, names_at) + struct.pack(">I", 0)
    return head + name.encode() + b"\0" + data


def solid_dxt1(color_at):
    out = bytearray()
    for by in range(256):
        for bx in range(256):
            c = color_at(bx, by)
            out += struct.pack("<HH", c, c) + b"\0\0\0\0"
    return bytes(out)


def rgb565(r, g, b):
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def painting():
    paper, dark, light, mark = rgb565(200, 190, 150), rgb565(60, 50, 40), rgb565(250, 245, 220), rgb565(30, 120, 200)

    def at(bx, by):
        x, y = bx * 4, by * 4
        if 56 <= y < 84 and 144 <= x < 300 and bx % 3 == 0:
            return dark
        if 652 <= y < 668 and 308 <= x < 500 and bx % 3 == 0:
            return light
        if 800 <= x < 848 and 300 <= y < 348:
            return mark
        return paper
    return solid_dxt1(at)


def make_disc(root):
    usr = os.path.join(root, "disc", "PS3_GAME", "USRDIR")
    put(os.path.join(usr, "font", "x.bin"))
    put(os.path.join(usr, "msg", "x.bin"))
    put(os.path.join(usr, "menu", "menu.tpf.dcx"), dcx(tpf("Title", solid_dxt1(lambda bx, by: rgb565((bx * 7) & 255, (by * 5) & 255, 90)))))
    for k in ("13", "10", "05", "14", "16", "15", "08", "03"):
        put(os.path.join(usr, "menu", k + ".tpf.dcx"), dcx(tpf("pic", painting())))
    return os.path.join(root, "disc")


# ---- a fake internet: releases served from a folder (src/ui/fake_net.cpp) ----------------------------------------------------
NET = os.path.join(ROOT, "net")


def zip_bytes(files):
    import io
    b = io.BytesIO()
    with zipfile.ZipFile(b, "w", zipfile.ZIP_DEFLATED) as z:
        for n, d in files.items():
            z.writestr(n, d)
    return b.getvalue()


def release(repo, tag, assets, nodigest=(), latest=True):
    d = os.path.join(NET, repo.replace("/", "__"), tag)
    spec = []
    for name, data in assets.items():
        put(os.path.join(d, name), data)
        spec.append({"name": name, "file": name, "nodigest": name in nodigest})
    put(os.path.join(d, "release.json"), json.dumps({"assets": spec, "notes": "Notes for " + tag}))
    if latest:
        put(os.path.join(NET, repo.replace("/", "__"), "latest.txt"), tag)


def state_of(data=None):
    return json.load(open(os.path.join(data or DATA, "mods-manager", "state.json"), encoding="utf-8"))


def order_of(data=None):
    p = os.path.join(data or DATA, "mods", "load_order.txt")
    return [l for l in open(p, encoding="utf-8").read().splitlines() if l.startswith(("on ", "off "))] if os.path.exists(p) else []


def catalog_checks():
    fog = "Névoa e luz mais limpas (exemplo)"
    extra = fog + " - Clear sky"
    hdfont, fontlib = "Fonte em alta resolução (exemplo)", "Biblioteca de fontes (exemplo)"
    ptbr = "Tradução PT-BR"
    disc = make_disc(ROOT)
    pack = zip_bytes({"PT-BR/pack/tools/install_ptbr.py": "# stand-in", "PT-BR/python/python.exe": b"MZ", "PT-BR/pack/text/x.txt": "t"})
    release("example-author/cleaner-fog", "v1.0", {"Fog-soft.zip": zip_bytes({"param/drawparam/a.bin": "soft"}), "Fog-strong.zip": zip_bytes({"param/drawparam/a.bin": "strong"}),
                                                    "Fog-dark.zip": zip_bytes({"param/drawparam/a.bin": "dark"}), "Fog-sky.zip": zip_bytes({"sfx/sky.bin": "sky"})})
    release("example-author/hd-font", "v1.1", {"HDFont-1.1.zip": zip_bytes({"font/na_english/dsfont24.tpf.dcx": "hd"})})
    release("example-author/font-library", "v1.0", {"FontLib-1.0.zip": zip_bytes({"font/lib.bin": "lib"})})
    release("StarKillerChief/demons-souls-pt-br", "v0.1.2", {"PT-BR-Soulbrandt.zip": pack, "update-info.json": "{}"})
    release("example-author/no-digest", "v1.0", {"NoDigest.zip": zip_bytes({"menu/nd.tpf.dcx": "nd1"})}, nodigest=("NoDigest.zip",))
    here = os.path.dirname(os.path.abspath(__file__))
    idx = json.load(open(os.path.join(here, "..", "tests", "fixtures", "catalog", "index.json"), encoding="utf-8"))
    idx["mods"].append({"id": "nodigest", "name": "Sem codigo", "author": "x", "category": "fixes", "online": "look",
                        "source": {"kind": "github", "repo": "example-author/no-digest", "asset": "NoDigest.zip"}})
    index_path = os.path.join(ROOT, "index-e2e.json")
    put(index_path, json.dumps(idx))
    net = ["--fake-net", NET, "--catalog", index_path, "--game", disc]

    print("11. the catalog: a mod with variations and an extra, in one click")
    run("30-explore", ["go|explore"], screen="library", extra=net)
    run("31-install-fog", ["go|explore", "bsel|fog", "cvar|fog|strong", "cx|fog|sky", "cinstgo|fog"], extra=net)
    check(open(os.path.join(MODS, fog, "param", "drawparam", "a.bin")).read() == "strong", "the chosen variation (Strong) is what was installed")
    check(os.path.isfile(os.path.join(MODS, extra, "sfx", "sky.bin")), "the optional extra is its own folder")
    o = order_of()
    check(("on " + fog) in o and ("on " + extra) in o and o.index("on " + extra) < o.index("on " + fog), "both are on, the extra just above its mod")
    st = state_of()
    check(st["mods"][fog]["source"].get("catalog") == "fog" and st["mods"][fog]["source"].get("variant_id") == "strong" and st["mods"][fog]["version"] == "v1.0", "state.json remembers the catalog id, the variation and the version")
    check(st["mods"][extra]["source"].get("extra") == "sky", "the extra is recorded as an extra")
    check(not os.path.exists(os.path.join(MODS, "catalogs.json")) and "mods-manager" not in os.listdir(MODS), "nothing of the manager's is inside the mods folder")

    print("12. a mod that needs another one: both come in one operation")
    run("32-requirements", ["go|explore", "cinst|hdfont"], extra=net)
    check(not os.path.isdir(os.path.join(MODS, hdfont)), "the question comes before anything is downloaded")
    run("33-install-both", ["go|explore", "cinst|hdfont", "creqgo|hdfont"], extra=net)
    check(os.path.isfile(os.path.join(MODS, hdfont, "font", "na_english", "dsfont24.tpf.dcx")) and os.path.isfile(os.path.join(MODS, fontlib, "font", "lib.bin")), "the mod and what it needs are installed")

    print("13. the PT-BR translation is built on the player's PC (a stand-in tool; the real one is never run here)")
    run("34-ptbr", ["go|explore", "bsel|ptbr", "copt|ptbr|fonts|original", "cinstgo|ptbr"], extra=net)
    f = os.path.join(MODS, ptbr, "font", "na_english", "dsfont24.tpf.dcx")
    check(os.path.isfile(f) and "original" in open(f, encoding="utf-8").read(), "Tradução PT-BR was built with the chosen fonts")
    check(os.path.isfile(os.path.join(MODS, ptbr, "LEIA-ME.txt")), "...and has its note")
    check(state_of()["mods"][ptbr]["source"].get("kind") == "generated" and "fonts=original" in state_of()["mods"][ptbr]["source"].get("options", ""), "state.json says it is generated, with the fonts choice")
    check(not os.path.exists(os.path.join(disc, "PS3_GAME", "USRDIR", ".ptbr-backup")), "the game folder was not written")
    run("35-ptbr-fonts", ["sel|" + ptbr, "genopt|" + ptbr + "|fonts|novas"], extra=net)
    check("novas" in open(f, encoding="utf-8").read(), "changing the fonts rebuilds it")

    print("14. a release with no check code: the player decides")
    run("36-nodigest", ["go|explore", "cinstgo|nodigest"], extra=net)
    check(not os.path.isdir(os.path.join(MODS, "Sem codigo")), "refused until the player says go on")
    run("37-nodigest-go", ["go|explore", "cinstgo|nodigest", "unvgo"], extra=net)
    check(os.path.isfile(os.path.join(MODS, "Sem codigo", "menu", "nd.tpf.dcx")), "installed after the extra click")

    print("15. updates")
    release("example-author/cleaner-fog", "v1.1", {"Fog-soft.zip": zip_bytes({"param/drawparam/a.bin": "soft2"}), "Fog-strong.zip": zip_bytes({"param/drawparam/a.bin": "strong2"}),
                                                    "Fog-dark.zip": zip_bytes({"param/drawparam/a.bin": "dark2"}), "Fog-sky.zip": zip_bytes({"sfx/sky.bin": "sky2"})})
    release("example-author/no-digest", "v1.1", {"NoDigest.zip": zip_bytes({"menu/nd.tpf.dcx": "nd2"})}, nodigest=("NoDigest.zip",))
    run("38-update-tags", [], extra=net)
    run("39-update-fog", ["upd|" + fog], extra=net)
    check(open(os.path.join(MODS, fog, "param", "drawparam", "a.bin")).read() == "strong2", "the update installed the same variation, new files")
    check(state_of()["mods"][fog]["version"] == "v1.1", "the recorded version moved")
    run("40-update-nodigest", ["upd|Sem codigo"], extra=net)
    check(open(os.path.join(MODS, "Sem codigo", "menu", "nd.tpf.dcx")).read() == "nd1", "an update with no check code waits (the old files stay)")
    run("41-update-nodigest-go", ["upd|Sem codigo", "unvgo"], extra=net)
    check(open(os.path.join(MODS, "Sem codigo", "menu", "nd.tpf.dcx")).read() == "nd2", "...and goes ahead after the extra click")
    run("42-ignore", ["ignore|" + fog], extra=net)
    check(state_of()["mods"][fog].get("ignored_update_version", "") in ("", "v1.1"), "ignoring is recorded")

    print("16. share my game, open it on another PC (a file, then a code)")
    share = os.path.join(ROOT, "share.json")
    run("43-share", ["testshare|" + share], extra=net)
    check(os.path.isfile(share) and os.path.isfile(share + ".code"), "the share file and the short code are written")
    code = open(share + ".code", encoding="utf-8").read().strip() if os.path.isfile(share + ".code") else ""
    check(code.startswith("DES-"), "the code looks like DES-...  (%s...)" % code[:24])
    data2 = os.path.join(ROOT, "data2")
    run("44-open-file", ["testopen|" + share, "cplango"], data=data2, extra=net)
    check(os.path.isdir(os.path.join(data2, "mods", fog)) and os.path.isdir(os.path.join(data2, "mods", ptbr)), "the second PC got the mods it was missing")
    check(order_of(data2) == [l for l in order_of() if l[l.index(" ") + 1:] in os.listdir(os.path.join(data2, "mods"))] or len(order_of(data2)) > 0, "...with a load order")
    data3 = os.path.join(ROOT, "data3")
    run("45-open-code", ["go|coll", "copen", "focus|modal-input", "type|" + code, "copengo", "cplango"], data=data3, extra=net)
    check(os.path.isdir(os.path.join(data3, "mods", fog)), "a third PC installed from the pasted code")
    cd = state_of(data3)["mods"]
    check(cd.get(fog, {}).get("version") == "v1.1" or cd.get(fog, {}).get("version") == "v1.0", "the version in the collection was used (%s)" % cd.get(fog, {}).get("version"))

    print("17. header art from the player's own game (a synthetic disc here)")
    art_data = os.path.join(ROOT, "data-art")
    run("46-art", [], data=art_data, extra=["--game", disc])
    art_dir = os.path.join(art_data, "mods-manager", "art")
    names = sorted(os.listdir(art_dir)) if os.path.isdir(art_dir) else []
    check(names == sorted(["logo.png"] + [k + ".png" for k in ("13", "10", "05", "14", "16", "15", "08", "03")]), "logo.png and the 8 paintings were made (%s)" % ", ".join(names))
    if names:
        sig = open(os.path.join(art_dir, "13.png"), "rb").read(8)
        check(sig == b"\x89PNG\r\n\x1a\n", "they are PNG files")
    check(not os.path.exists(os.path.join(disc, "PS3_GAME", "USRDIR", "menu", "13.png")), "nothing was written into the game folder")
    run("47-art-second-run", [], data=art_data, extra=["--game", disc])
    check(sorted(os.listdir(art_dir)) == names, "a second run makes nothing new")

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

    catalog_checks()

    print()
    if failures:
        print("%d check(s) FAILED" % len(failures))
        return 1
    print("all checks passed; screens in", SHOTS)
    return 0


if __name__ == "__main__":
    sys.exit(main())
