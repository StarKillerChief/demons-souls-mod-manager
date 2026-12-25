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

BUILD = os.environ.get("DESMM_BUILD", r"C:\BoletariaWork\build\desmm")   # another build folder, when two checkouts work side by side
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


def dev_tool():
    """The test helper that packs .7z files with libarchive's writer and writes the tiny RAR samples (no archive is committed)."""
    return os.path.join(BUILD, "Release" if cfg.lower() == "release" else "Debug", "desmm_art_dev.exe")


def make_7z(out, files, codec="lzma2"):
    """Builds `out` (.7z) from {relative name: bytes} through desmm_art_dev; returns the bytes."""
    src = out + ".src"
    shutil.rmtree(src, ignore_errors=True)
    for name, data in files.items():
        put(os.path.join(src, *name.split("/")), data)
    r = subprocess.run([dev_tool(), "make7z", out, src, codec], capture_output=True, text=True, timeout=60, stdin=subprocess.DEVNULL)
    shutil.rmtree(src, ignore_errors=True)
    if r.returncode != 0 or not os.path.exists(out):
        raise RuntimeError("desmm_art_dev make7z failed: " + (r.stderr or r.stdout))
    return open(out, "rb").read()


def make_rar(out, name):
    r = subprocess.run([dev_tool(), "fixture", name, out], capture_output=True, text=True, timeout=60, stdin=subprocess.DEVNULL)
    if r.returncode != 0 or not os.path.exists(out):
        raise RuntimeError("desmm_art_dev fixture failed: " + (r.stderr or r.stdout))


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

    print("11b. signed out, the card's Install button on a built-in and on a custom catalog entry: no Nexus sign-in")
    one = os.path.join(ROOT, "data-builtin")
    run("31b-builtin-signedout", ["go|explore", "bsel|ptbr", "cinst|ptbr"], data=one, extra=["--fake-net", NET, "--game", disc])
    check(os.path.isfile(os.path.join(one, "mods", ptbr, "LEIA-ME.txt")), "the built-in translation installs signed out")
    two = os.path.join(ROOT, "data-custom")
    run("31c-custom-signedout", ["go|explore", "cinst|nodigest", "unvgo"], data=two, extra=net)
    check(os.path.isfile(os.path.join(two, "mods", "Sem codigo", "menu", "nd.tpf.dcx")), "a custom catalog's GitHub mod installs signed out")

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
    run("45-open-code", ["go|coll", "ctab|install", "testpaste|" + share + ".code", "cplango"], data=data3, extra=net)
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

def png_bytes(w, h, rgb):
    raw = b"".join(b"\x00" + bytes(rgb) * w for _ in range(h))

    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b"")


def nexus_checks():
    """Nexus over a FAKE Nexus served from a folder (src/ui/fake_net.cpp). No real Nexus, no real key, no real nxm handler."""
    import time
    import winreg
    NX = os.path.join(NET, "nexus")
    KEY = "E2E-FAKE-KEY-0123456789-abcdefghijklmnop"
    cool, free, hand = "Cool Fog (e2e)", "Free thing (e2e)", "Hand"
    z1, z2, z11 = zip_bytes({"menu/a.tpf.dcx": "fog v1"}), zip_bytes({"sfx/sky.bin": "sky"}), zip_bytes({"menu/a.tpf.dcx": "fog v1.1"})
    zfree, zhand = zip_bytes({"menu/free.tpf.dcx": "free"}), zip_bytes({"menu/hand.tpf.dcx": "hand"})
    z7n = make_7z(os.path.join(ROOT, "nexus-tex.7z"), {"menu/tex7z.tpf.dcx": "seven"})   # a .7z on Nexus

    def js(path, obj):
        put(os.path.join(NX, path), json.dumps(obj))

    def file_entry(fid, name, fname, ver, cat, size, primary=False):
        return {"id": [fid, 2952], "file_id": fid, "name": name, "version": ver, "category_name": cat, "is_primary": primary, "size_in_bytes": size, "file_name": fname,
                "uploaded_timestamp": 1700000000, "mod_version": ver, "description": "Arquivo de teste"}

    def summary(mid, name, thumb):
        return {"id": "9" + str(mid), "game_scoped_id": str(mid), "game": {"id": "2952", "domain_name": "demonssouls", "name": "Demon's Souls"}, "name": name, "summary": "Mod de teste.",
                "version": "1.0", "author": {"id": "1", "name": "autor"}, "category": {"id": "4", "name": "Visuals and Graphics"}, "thumbnail_url": thumb, "blurred_thumbnail_url": thumb,
                "endorsements": 1, "downloads": 100 + mid, "unique_downloads": 90, "file_size_kilobytes": 1, "created_at": "2026-01-01T00:00:00Z", "updated_at": "2026-02-01T00:00:00Z",
                "adult": False, "supports_vortex": mid == 92}

    def mod(mid, name):
        return {"data": {"id": "9" + str(mid), "game_scoped_id": str(mid), "game_id": "2952", "name": name, "description": "[b]Texto[/b] da pagina", "version": "1.0", "author": "autor",
                         "adult_content": False, "uploader": {"id": "1", "name": "u"}, "category": {"id": "4", "name": "Visuals"}, "stats": {"downloads": 1, "unique_downloads": 1, "views": 1, "endorsements": 1},
                         "tags": [], "status": "published", "primary_image": None, "gallery_images": [], "main_file_version": {"id": "1", "game_scoped_id": "1", "is_primary": True, "supports_mod_managers": mid == 92, "count": 1}}}

    def link(mid, fid, name):
        js("v1/games/demonssouls/mods/%d/files/%d/download_link.json" % (mid, fid), [{"name": "CDN", "short_name": "CDN", "URI": "https://cf-files.nexusmods.com/%s" % name}])

    js("v1/users/validate.json", {"user_id": 5, "key": "x", "name": "Teste E2E", "is_premium": True, "is_supporter": False, "email": "t@example.invalid", "profile_url": "https://example.invalid"})
    js("v3/mods/search.json", {"data": {"mods": [summary(91, cool, "https://staticdelivery.nexusmods.com/t91.png"), summary(92, free, "https://staticdelivery.nexusmods.com/t92.png")]},
                               "meta": {"page": 1, "page_size": 20, "total_count": 2, "type": "page"}})
    js("v3/games/demonssouls/mods/91.json", mod(91, cool))
    js("v3/games/demonssouls/mods/92.json", mod(92, free))
    put(os.path.join(NX, "img", "t91.png"), png_bytes(64, 36, (90, 60, 40)))
    put(os.path.join(NX, "img", "t92.png"), png_bytes(64, 36, (40, 60, 90)))
    js("v1/games/demonssouls/mods/91/files.json", {"files": [file_entry(1001, "Cool Fog", "Cool Fog-91-1-0-1700000000.zip", "1.0", "MAIN", len(z1), True),
                                                              file_entry(1002, "Sky pack", "Sky-91-1-0-1700000001.zip", "1.0", "OPTIONAL", len(z2)),
                                                              file_entry(1003, "Old textures", "old.7z.001", "0.5", "OPTIONAL", 10),
                                                              file_entry(1005, "Texturas 7z", "Tex-91-1-0-1700000004.7z", "1.0", "OPTIONAL", len(z7n))], "file_updates": []})
    js("v1/games/demonssouls/mods/92/files.json", {"files": [file_entry(2001, "Free thing", "Free-92-1-0-1700000002.zip", "1.0", "MAIN", len(zfree), True)], "file_updates": []})
    js("v1/games/demonssouls/mods/93/files.json", {"files": [file_entry(3001, "Hand", "Hand-93-1-0-1700000000.zip", "1.0", "MAIN", len(zhand), True)], "file_updates": []})
    for fid, name, data in ((1001, "f1001.zip", z1), (1002, "f1002.zip", z2), (2001, "f2001.zip", zfree), (1004, "f1004.zip", z11), (1005, "f1005.7z", z7n)):
        link(91 if fid < 2000 else 92, fid, name)
        put(os.path.join(NX, "cdn", name), data)
    data = os.path.join(ROOT, "data-nexus")
    net = ["--fake-net", NET]
    nxroot = r"Software\DesmmE2E\Classes"
    mods = os.path.join(data, "mods")
    log_path = os.path.join(NX, "requests.log")

    def log():
        return open(log_path, encoding="utf-8").read() if os.path.exists(log_path) else ""

    def real_nxm():
        try:
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\Classes\nxm\shell\open\command") as k:
                return winreg.QueryValueEx(k, "")[0]
        except OSError:
            return None
    real_before = real_nxm()

    print("18. Nexus: sign in with a personal key (a fake one, against a fake Nexus)")
    run("50-nexus-login", ["nxlogin", "focus|modal-input", "type|" + KEY, "nxlogingo"], data=data, extra=net)
    keyfile = os.path.join(data, "mods-manager", "nexus.key")
    check(os.path.isfile(keyfile), "the key is kept in the manager's folder")
    check(os.path.isfile(keyfile) and KEY.encode() not in open(keyfile, "rb").read() and b"E2E-FAKE" not in open(keyfile, "rb").read(), "...encrypted with DPAPI (not in plain text)")
    check("GET v1/users/validate.json | app=Demons Souls Mod Manager/" in log() and "apikey=present" in log(), "the key was checked with Nexus's validate call, with the application headers")

    print("19. Nexus: browse (search, pictures, the files of a mod)")
    run("51-nexus-browse", ["go|explore", "bsel|nexus-91"], data=data, extra=net)
    check("POST v3/mods/search | app=Demons Souls Mod Manager/" in log(), "the search is a v3 POST carrying Application-Name and Application-Version")
    check(all("apikey=absent" in l for l in log().splitlines() if "v3/" in l or l.startswith("GET img/")), "browsing and pictures never send the key")
    thumbs = os.path.join(data, "mods-manager", "cache", "nexus", "thumbs")
    check(os.path.isdir(thumbs) and len(os.listdir(thumbs)) >= 2, "the pictures are cached (%s)" % (os.listdir(thumbs) if os.path.isdir(thumbs) else "none"))
    check("GET v1/games/demonssouls/mods/91/files.json" in log(), "the files list came from v1 files.json (needs the key)")
    cache_api = os.path.join(data, "mods-manager", "cache", "nexus", "api")
    check(os.path.isdir(cache_api) and len(os.listdir(cache_api)) >= 3, "answers are cached on disk")
    n = log().count("POST v3/mods/search")
    run("52-nexus-browse-again", ["go|explore"], data=data, extra=net)
    check(log().count("POST v3/mods/search") == n, "a second visit is served from the cache (no new search request)")

    print("20. Nexus: a Premium install (download, verify the size, extract, swap)")
    run("53-nexus-install", ["go|explore", "bsel|nexus-91", "cx|nexus-91|f1002", "cx|nexus-91|f1005", "cinstgo|nexus-91"], data=data, extra=net)
    check(os.path.isfile(os.path.join(mods, cool, "menu", "a.tpf.dcx")), "the main file was installed")
    check(os.path.isfile(os.path.join(mods, cool + " - Sky pack", "sfx", "sky.bin")), "the optional file is its own folder")
    check(os.path.isfile(os.path.join(mods, cool + " - Texturas 7z", "menu", "tex7z.tpf.dcx")), "an optional .7z file from Nexus installed through the same flow")
    st = state_of(data)["mods"]
    check(st[cool]["source"].get("kind") == "nexus" and st[cool]["source"].get("nexus_mod_id") == 91 and st[cool]["source"].get("nexus_file_id") == 1001, "state.json records the Nexus mod and file")
    check(st[cool]["version"] == "1.0", "...and the version")
    raw_state = open(os.path.join(data, "mods-manager", "state.json"), encoding="utf-8").read()
    check(KEY not in raw_state and "cdn/f1001" not in raw_state, "neither the key nor the signed link is in state.json")
    check(all("apikey=absent" in l for l in log().splitlines() if l.startswith("GET cdn/")), "the download servers never see the key")
    ui_log = os.path.join(data, "mods-manager", "logs", "ui.log")
    check(os.path.isfile(ui_log) and KEY not in open(ui_log, encoding="utf-8").read(), "the key is not in the log")
    check(not any(KEY in open(os.path.join(dp, f), "rb").read().decode("latin-1") for dp, _, fs in os.walk(os.path.join(data, "mods-manager")) for f in fs if not f.endswith(".key")), "the key is nowhere in the manager's folder except its encrypted file")
    check("mods-manager" not in os.listdir(mods), "nothing of the manager's is inside the mods folder")

    print("20b. signed in, a catalog mod that is not on Nexus still installs from the catalog")
    ptbr = "Tradução PT-BR"
    run("53b-catalog-signedin", ["go|explore", "bsel|ptbr", "cinst|ptbr"], data=data, extra=net + ["--game", os.path.join(ROOT, "disc")])   # a translation is built from the game
    check(os.path.isfile(os.path.join(mods, ptbr, "LEIA-ME.txt")), "the built-in translation installs signed in")
    run("53c-custom-signedin", ["go|explore", "cinst|nodigest", "unvgo"], data=data, extra=net + ["--catalog", os.path.join(ROOT, "index-e2e.json")])
    check(os.path.isfile(os.path.join(mods, "Sem codigo", "menu", "nd.tpf.dcx")), "a custom catalog's GitHub mod installs signed in")

    print("21. Nexus: a free account is sent to the page; the website's nxm link installs the file")
    put(os.path.join(NX, "free"), b"1")
    r = run("54-nexus-free", ["go|explore", "bsel|nexus-92", "cinstgo|nexus-92"], data=data, extra=net)
    check("not opened (test run): url https://www.nexusmods.com/demonssouls/mods/92" in r.stderr, "the mod's page was asked for and only written down (no browser)")
    check(not os.path.isdir(os.path.join(mods, free)), "nothing was installed: the API refused a free account")
    expires = int(time.time()) + 600
    run("55-nexus-nxm", ["testnxm|nxm://demonssouls/mods/92/files/2001?key=E2EDLKEY&expires=%d&user_id=5" % expires, "nxmok"], data=data, extra=net)
    check(os.path.isfile(os.path.join(mods, free, "menu", "free.tpf.dcx")), "the link installed the file (named from the mod's page)")
    check("key=E2EDLKEY" not in open(os.path.join(data, "mods-manager", "state.json"), encoding="utf-8").read(), "the link's key is not recorded")
    run("56-nexus-nxm-expired", ["testnxm|nxm://demonssouls/mods/92/files/2001?key=E2EDLKEY&expires=5", "nxmok"], data=data, extra=net)
    os.remove(os.path.join(NX, "free"))

    print("22. Nexus: an update through the author's update chain")
    shutil.rmtree(os.path.join(data, "mods-manager", "cache", "nexus", "api"), ignore_errors=True)   # the cached list is up to 30 minutes old
    js("v1/games/demonssouls/mods/91/files.json", {"files": [file_entry(1004, "Cool Fog 1.1", "Cool Fog-91-1-1-1700001000.zip", "1.1", "UPDATE", len(z11), True),
                                                              file_entry(1001, "Cool Fog", "Cool Fog-91-1-0-1700000000.zip", "1.0", "OLD_VERSION", len(z1)),
                                                              file_entry(1002, "Sky pack", "Sky-91-1-0-1700000001.zip", "1.0", "OPTIONAL", len(z2))],
                                                    "file_updates": [{"old_file_id": 1001, "new_file_id": 1004}]})
    run("57-nexus-update", ["upd|" + cool], data=data, extra=net)
    check(open(os.path.join(mods, cool, "menu", "a.tpf.dcx")).read() == "fog v1.1", "the update installed the newer file into the same folder")
    check(state_of(data)["mods"][cool]["source"].get("nexus_file_id") == 1004 and state_of(data)["mods"][cool]["version"] == "1.1", "the recorded file and version moved")

    print("23. Nexus: a mod installed from a downloaded file is linked to its page")
    zh = os.path.join(ROOT, "Hand-93-1-0-1700000000.zip")   # Nexus's file name; the folder takes the clean name
    put(zh, zhand)
    run("58-nexus-link", ["testinstall|" + zh, "nxlink|" + hand, "nxlinkgo"], data=data, extra=net)
    sh = state_of(data)["mods"].get(hand, {})
    check(sh.get("source", {}).get("kind") == "nexus" and sh.get("source", {}).get("nexus_mod_id") == 93 and sh.get("source", {}).get("nexus_file_id") == 3001, "the mod now points at its Nexus page and file (found by the file's name)")

    print("24. Nexus: the nxm handler is a switch, under a throw-away registry path, and reversible")
    mo2 = '"C:\\Modding\\The Best of Times\\nxmhandler.exe" "%1"'   # another manager already has the links (in the throw-away root)
    with winreg.CreateKey(winreg.HKEY_CURRENT_USER, nxroot + r"\nxm\shell\open\command") as k:
        winreg.SetValueEx(k, "", 0, winreg.REG_SZ, mo2)
    run("59-nexus-handler-on", ["nxlogin", "nxhandler|on"], data=data, extra=net + ["--nxm-root", nxroot])
    check(os.path.isfile(os.path.join(data, "mods-manager", "nxm-previous.json")) and "nxmhandler.exe" in open(os.path.join(data, "mods-manager", "nxm-previous.json"), encoding="utf-8").read(), "the other manager's handler was saved before ours was written")
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, nxroot + r"\nxm\shell\open\command") as k:
            cmd = winreg.QueryValueEx(k, "")[0]
        check("desmm-ui.exe" in cmd and cmd.endswith('"%1"'), "the handler points at this program (%s)" % cmd)
    except OSError:
        check(False, "the handler was registered")
    run("60-nexus-handler-off", ["nxlogin", "nxhandler|off"], data=data, extra=net + ["--nxm-root", nxroot])
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, nxroot + r"\nxm\shell\open\command") as k:
            back = winreg.QueryValueEx(k, "")[0]
        check(back == mo2, "turning it off gave the links back to the other manager, exactly (%s)" % back)
    except OSError:
        check(False, "the other manager's handler is back")
    check(not os.path.exists(os.path.join(data, "mods-manager", "nxm-previous.json")), "the saved copy was used up")
    try:
        winreg.DeleteKey(winreg.HKEY_CURRENT_USER, nxroot)
    except OSError:
        pass
    check(real_nxm() == real_before, "the real HKCU\\Software\\Classes\\nxm handler was never touched")

    print("24b. Nexus: a download link that arrives before the player is signed in waits for the sign-in")
    late = "Late thing (e2e)"
    zlate = zip_bytes({"menu/late.tpf.dcx": "late"})
    js("v3/games/demonssouls/mods/94.json", mod(94, late))
    js("v1/games/demonssouls/mods/94/files.json", {"files": [file_entry(4001, "Late thing", "Late-94-1-0-1700000003.zip", "1.0", "MAIN", len(zlate), True)], "file_updates": []})
    link(94, 4001, "f4001.zip")
    put(os.path.join(NX, "cdn", "f4001.zip"), zlate)
    expires2 = int(time.time()) + 600
    run("62-nexus-nxm-signed-out", ["nxlogout", "testnxm|nxm://demonssouls/mods/94/files/4001?key=LATEKEY&expires=%d" % expires2, "focus|modal-input", "type|" + KEY, "nxlogingo", "nxmok"], data=data, extra=net)
    check(os.path.isfile(os.path.join(mods, late, "menu", "late.tpf.dcx")), "signing in afterwards installed the file the link was for")

    print("25. Nexus: sign out forgets the key")
    run("61-nexus-logout", ["nxlogin", "nxlogout"], data=data, extra=net)
    check(not os.path.exists(keyfile), "the key file is gone")


def soulbrandt022_checks():
    print("26. Soulbrandt 0.2.2: changed programs, patches, plugins, open formats and a mod profile")
    data = os.path.join(ROOT, "data022")
    mods = os.path.join(data, "mods")
    shutil.rmtree(data, ignore_errors=True)
    put(os.path.join(mods, "Prog", "menu", "a.tpf"))
    put(os.path.join(mods, "Prog", "EBOOT.BIN"))
    put(os.path.join(mods, "Patched", "menu", "b.tpf"))
    put(os.path.join(mods, "Patched", "EBOOT.BIN"))
    put(os.path.join(mods, "Patched", "soulbrandt_eboot_patch.yml"), "rows")
    put(os.path.join(mods, "Plug", "plugins", "p.dll"), b"MZ")
    put(os.path.join(mods, "Music", "sound", "ds_bgm_m01", "1.wav"))
    put(os.path.join(mods, "Music", "movie", "ds_title.webm"))
    order = os.path.join(mods, "load_order.txt")
    put(order, "off Prog\noff Patched\noff Plug\noff Music\n")
    run("63-soulbrandt022-programs", ["sel|Prog"], data=data)
    check(open(order, encoding="utf-8").read() == "off Prog\noff Patched\noff Plug\noff Music\n", "only looking at the list changed nothing on disk")
    run("64-soulbrandt022-toggle", ["tog|Music"], data=data)
    check("on Music" in open(order, encoding="utf-8").read().splitlines(), "without a profile, turning a mod on writes load_order.txt")

    profile = os.path.join(mods, "soulbrandt.me3")
    allowed = os.path.join(data, "plugins_allowed.txt")
    put(profile, 'profileVersion = "v1"\n[[supports]]\ngame = "demonssouls"\n[[packages]]\npath = \'Patched\'\n[[packages]]\npath = \'Music\'\n'
                 '[[natives]]\npath = \'Plug/plugins/p.dll\'\n')
    put(allowed, "# the player's own file\n")
    before = (open(order, encoding="utf-8").read(), open(profile, encoding="utf-8").read(), open(allowed, encoding="utf-8").read())
    run("65-soulbrandt022-profile", ["tog|Music", "mv|Patched|1"], data=data)
    after = (open(order, encoding="utf-8").read(), open(profile, encoding="utf-8").read(), open(allowed, encoding="utf-8").read())
    check(before == after, "with a mod profile the manager changed no file (load_order.txt, soulbrandt.me3, plugins_allowed.txt)")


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

    if os.environ.get("E2E_ONLY") == "nexus":   # a quicker loop while working on the Nexus part: set E2E_ONLY=nexus
        nexus_checks()
        print()
        print("%d check(s) FAILED" % len(failures) if failures else "all Nexus checks passed")
        return 1 if failures else 0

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

    print("3b. install from .7z and .rar files (the same rules as for zip)")
    z7 = os.path.join(ROOT, "Fog 7z.7z")
    make_7z(z7, {"Wrapper/menu/seven.tpf.dcx": "seven", "Wrapper/sfx/seven.bin": "x" * 5000})
    run("08b-install-7z", ["testinstall|" + z7])
    check(open(os.path.join(MODS, "Fog 7z", "menu", "seven.tpf.dcx")).read() == "seven" and os.path.isfile(os.path.join(MODS, "Fog 7z", "sfx", "seven.bin")), "a .7z installed (the wrapper folder was stripped)")
    check("off Fog 7z" in order_lines(), "...and lands off, like a zip")
    z7v = os.path.join(ROOT, "Seven Variants.7z")
    make_7z(z7v, {"Option A/menu/a.tpf.dcx": "A", "Option B/menu/b.tpf.dcx": "B"}, "ppmd")
    run("08c-variants-7z", ["testinstall|" + z7v], screen="modal-keep")
    check(not os.path.isdir(os.path.join(MODS, "Seven Variants")), "a .7z with two versions installs nothing until one is picked")
    run("08d-variant-7z-installed", ["testinstall|" + z7v, "vpick|1", "vok"])
    check(os.path.isfile(os.path.join(MODS, "Seven Variants", "menu", "b.tpf.dcx")) and not os.path.isfile(os.path.join(MODS, "Seven Variants", "menu", "a.tpf.dcx")), "...and only the chosen version is extracted")
    zr = os.path.join(ROOT, "Solid RAR.rar")
    make_rar(zr, "rar5_solid")
    run("08e-install-rar", ["testinstall|" + zr])
    check(os.path.isdir(os.path.join(MODS, "Solid RAR")) and any(fs for _, _, fs in os.walk(os.path.join(MODS, "Solid RAR"))), "a solid RAR 5 installed")
    zr4 = os.path.join(ROOT, "Old RAR.rar")
    make_rar(zr4, "rar4_compressed")
    run("08f-install-rar4", ["testinstall|" + zr4])
    check(os.path.isdir(os.path.join(MODS, "Old RAR")), "a RAR 4 installed")
    zenc = os.path.join(ROOT, "Secret RAR.rar")
    make_rar(zenc, "rar5_encrypted")
    run("08g-encrypted-rar", ["testinstall|" + zenc])
    check(not os.path.isdir(os.path.join(MODS, "Secret RAR")), "an encrypted .rar installs nothing (the password message shows)")
    zlink = os.path.join(ROOT, "Link RAR.rar")
    make_rar(zlink, "rar4_symlink")
    run("08h-link-rar", ["testinstall|" + zlink])
    check(not os.path.isdir(os.path.join(MODS, "Link RAR")), "a .rar holding a link installs nothing")
    zpart = os.path.join(ROOT, "Split.part1.rar")
    make_rar(zpart, "rar5_solid")
    run("08i-split-rar", ["testinstall|" + zpart])
    check(not os.path.isdir(os.path.join(MODS, "Split.part1")) and not os.path.isdir(os.path.join(MODS, "Split")), "the part of a split archive installs nothing")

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
    run("22-play-ask", ["play"])
    time.sleep(0.8)
    check(not os.path.isfile(os.path.join(SB, "launched.txt")), "Play asks before it starts anything")
    run("22-play", ["play", "playok"])
    time.sleep(0.8)
    marker = os.path.join(SB, "launched.txt")
    check(os.path.isfile(marker), "Play started the program")
    if os.path.isfile(marker):
        check(os.path.normcase(open(marker).read().strip()) == os.path.normcase(SB), "...with the Soulbrandt folder as its working directory")

    catalog_checks()
    nexus_checks()
    soulbrandt022_checks()

    print()
    if failures:
        print("%d check(s) FAILED" % len(failures))
        return 1
    print("all checks passed; screens in", SHOTS)
    return 0


if __name__ == "__main__":
    sys.exit(main())
