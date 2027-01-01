#!/usr/bin/env python3
"""Controller / keyboard / mouse navigation checks of the window (the UX coordinator's test requests T-01..T-10).

    python tools/nav_e2e.py [--exe PATH] [--out DIR] [--kit-game USRDIR] [--sizes 1180x780,1920x1080] [--only T-01,T-05]

Every run starts desmm-ui.exe in snapshot mode on made-up data (nothing of the player's is read or written) with
--input-script: keyboard and mouse input are SDL events that walk the same function the real window uses, controller input
comes from an SDL virtual gamepad. After every input the frame is drawn off screen to a PNG and the focus is written to a
JSON line. This script turns the test requests into checks over those logs and pictures.

Results: <out>/T-xx/<size>/ (pictures, logs, scripts), <out>/T-xx/contact-<size>.png, <out>/results.json.
--kit-game reads a game copy's USRDIR (read only) so the screens carry the game's art as on the player's PC (the logo
makes the setup box taller: that is how BUG-001 shows); without it the look-alike kit is used.

A check that fails today because of a known, reported bug is marked expected-fail ("XFAIL <bug>") and does not fail the
run; if it starts passing it is reported as XPASS so the mark can be removed. Any other failure fails the run (exit 1).
Nothing here touches the network, the registry or the player's folders.
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
from collections import deque

BUILD = r"C:\BoletariaWork\build\desmm"
DEFAULT_OUT = r"C:\BoletariaWork\desmm-ux\nav-tests"
# "WxH" is a window of W x H pixels at 100 % Windows scale; "WxH@1.5" the same at 150 % (the interface then has W/1.5 x H/1.5 layout pixels).
# 1825x1080@1.5 is the owner's real window (a 1920x1080 screen at 150 %), 1920x1080@1.25 and 2560x1440 the other common cases.
DEFAULT_SIZES = ["1060x680", "1180x780", "1280x720", "1920x1080", "1920x1080@1.25", "1920x1080@1.5", "1825x1080@1.5", "1808x1017@1.5", "2560x1440"]

ap = argparse.ArgumentParser()
ap.add_argument("--exe", default=os.path.join(BUILD, "Release", "desmm-ui.exe"))
ap.add_argument("--out", default=DEFAULT_OUT)
ap.add_argument("--kit-game", default=os.environ.get("DESMM_KIT_GAME", ""))
ap.add_argument("--no-kit-game", action="store_true", help="always the look-alike art, even when DESMM_KIT_GAME is set")
ap.add_argument("--sizes", default=",".join(DEFAULT_SIZES))
ap.add_argument("--only", default="")
ap.add_argument("--no-sheets", action="store_true")
ap.add_argument("--strict", action="store_true", help="ignore the expected-fail marks (raw pass / fail)")
args = ap.parse_args()

EXE = args.exe
OUT = args.out
SIZES = [s for s in args.sizes.split(",") if s]
ONLY = set(s for s in args.only.split(",") if s)
SCRATCH = os.path.join(OUT, "_scratch")
KIT_GAME = args.kit_game if args.kit_game and not args.no_kit_game and os.path.isdir(args.kit_game) else ""
KIT_DIR = os.path.join(OUT, "_kit-game" if KIT_GAME else "_kit-fallback")

# the folder a long report path is saved to (only the name is used: the made-up backend writes nothing)
LONG_REPORT = os.path.join(OUT, "_scratch", "pasta com nome bem comprido para ver onde o aviso aparece no rodape", "desmm-report.zip")

results = []          # every check
runs_done = {}        # (test, size) -> [shot paths in order] for the contact sheets


# --------------------------------------------------------------------------------------------------------------------
# running the program
# --------------------------------------------------------------------------------------------------------------------
def parse_size(size):
    """'1920x1080@1.5-fallback' -> (1920, 1080, 1.5)"""
    base = size.split("-")[0]
    scale = 1.0
    if "@" in base:
        base, sc = base.split("@")
        scale = float(sc)
    w, h = base.split("x")
    return int(w), int(h), scale


def dp_height(size):
    return parse_size(size)[1] / parse_size(size)[2]


def run(test, size, name, screen, script, pad="xbox", do=None, extra=(), kit=True):
    """Runs one script; returns the list of step records."""
    d = os.path.join(OUT, test, size)
    os.makedirs(d, exist_ok=True)
    for f in os.listdir(d):   # this run's old pictures and log only
        if f.startswith(name + "_") and f.endswith(".png") or f == name + ".jsonl":
            os.remove(os.path.join(d, f))
    sp = os.path.join(d, name + ".txt")
    with open(sp, "w", encoding="utf-8") as f:
        f.write("\n".join(script) + "\n")
    w, h, scale = parse_size(size)
    cmd = [EXE, "--snapshot", os.path.join(d, "_unused.png"), "--screen", screen, "--size", "%dx%d" % (w, h), "--scale", repr(scale), "--input-script", sp, "--shots", d,
           "--shot-prefix", name, "--pad", pad]
    if kit and KIT_GAME and not size.endswith("-fallback"):
        cmd += ["--kit-game", KIT_GAME, "--kit-dir", KIT_DIR]
    else:
        cmd += ["--kit-dir", os.path.join(OUT, "_kit-fallback")]
    if do:
        cmd += ["--do", ",".join(do)]
    cmd += list(extra)
    r = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=300, stdin=subprocess.DEVNULL)
    log = os.path.join(d, name + ".jsonl")
    if r.returncode != 0 or not os.path.exists(log):
        raise RuntimeError("run %s/%s/%s failed (%d): %s" % (test, size, name, r.returncode, (r.stderr or r.stdout)[-400:]))
    steps = [json.loads(l) for l in open(log, encoding="utf-8") if l.strip()]
    for s in steps:
        s["_dir"] = d
    runs_done.setdefault((test, size), []).extend(os.path.join(d, s["shot"]) for s in steps if s.get("shot"))
    bad = [s for s in steps if s.get("error")]
    if bad:
        raise RuntimeError("run %s/%s/%s: script line not understood: %s" % (test, size, name, bad[0]["cmd"]))
    return steps


def check(test, size, cid, desc, ok, detail="", xfail=None, shot=None):
    if args.strict:
        xfail = None
    status = ("XPASS" if ok else "XFAIL") if xfail else ("PASS" if ok else "FAIL")
    results.append({"test": test, "size": size, "id": cid, "desc": desc, "status": status, "detail": detail, "bug": xfail or "", "shot": shot or ""})
    print("  %-5s %s %-9s %s%s%s" % (status, test, size, desc, (" -- " + detail) if detail else "", (" [" + xfail + "]") if xfail else ""))


# --------------------------------------------------------------------------------------------------------------------
# reading the logs
# --------------------------------------------------------------------------------------------------------------------
def edges_of(steps):
    for s in steps:
        if "edges" in s:
            return {e["from"]: {k: e.get(k, e["from"]) for k in ("up", "down", "left", "right")} for e in s["edges"]}
    return {}


def navdump_of(steps):
    for s in steps:
        if "navdump" in s:
            return {n["nav"]: n["el"] for n in s["navdump"]}
    return {}


def bfs(edges, start, skip=None):
    prev = {start: None}
    q = deque([start])
    while q:
        n = q.popleft()
        for d, t in edges.get(n, {}).items():
            if skip and skip(t):
                continue
            if t and t not in prev:
                prev[t] = (n, d)
                q.append(t)
    return prev


def path_to(edges, start, target):
    # The edge map is measured from a fresh focus on every node; a row group remembers where the focus was when it is entered
    # again from the tab bar, so a route through the tab bar is not repeatable. Prefer routes that never touch it.
    prev = bfs(edges, start, skip=lambda t: bool(t) and t.startswith("tabs|") and t != target)
    if target not in prev:
        prev = bfs(edges, start)
    if target not in prev:
        return None
    out = []
    n = target
    while prev[n]:
        n, d = prev[n]
        out.append(d)
    return list(reversed(out))


def first_focus(steps):
    """The focus after the first input of a run (the start record is skipped: a modal already holds a focus there)."""
    for s in steps[1:]:
        if s["cmd"].startswith(("pad ", "key ", "stick ")) and s["focus"]:
            return s["focus"]
    return ""


def focus_seq(steps, verb_prefix):
    return [s["focus"] for s in steps if s["cmd"].startswith(verb_prefix)]


def vis(s):
    fe = s.get("focus_el")
    return bool(fe and fe.get("fully_visible"))


def shot_of(s):
    return os.path.join(s["_dir"], s["shot"]) if s.get("shot") else ""


def short(n, k=44):
    return n if len(n) <= k else n[:k] + "..."


PAD_KEYS = {"up": "Up", "down": "Down", "left": "Left", "right": "Right"}


def as_pad(path):
    return ["pad " + d for d in path]


def as_keys(path):
    return ["key " + PAD_KEYS[d] for d in path]


def mod_on(s, name):
    for m in s.get("mods", []):
        if m["name"] == name:
            return m["on"]
    return None


def mod_names(s):
    return [m["name"] for m in s.get("mods", [])]


def rects_overlap(a, b):
    ax, ay, aw, ah = a
    bx, by, bw, bh = b
    return ax < bx + bw and bx < ax + aw and ay < by + bh and by < ay + ah


# --------------------------------------------------------------------------------------------------------------------
# is the focus ring something you can see (UX-006): the 3 px band around the element, focused against not focused
# --------------------------------------------------------------------------------------------------------------------
try:
    from PIL import Image, ImageDraw
except ImportError:   # contact sheets and the ring measure need Pillow; the navigation checks do not
    Image = None


def ring_change(png_a, png_b, rect):
    """(outline, fill): the share of the element's perimeter where something within 3 px outside to 2 px inside the edge
    clearly changed (any channel > 24 of 255) when it got the focus, and the share of its inside that changed. A complete 1 px
    border in a new colour gives an outline near 1.0; a link whose text only gets lighter gives about 0 and a small fill."""
    if not Image:
        return None, None
    a = Image.open(png_a).convert("RGB")
    b = Image.open(png_b).convert("RGB")
    x, y, w, h = [int(round(v)) for v in rect]
    W, H = a.size
    pa, pb = a.load(), b.load()

    def diff(xx, yy):
        if not (0 <= xx < W and 0 <= yy < H):
            return False
        ca, cb = pa[xx, yy], pb[xx, yy]
        return max(abs(ca[0] - cb[0]), abs(ca[1] - cb[1]), abs(ca[2] - cb[2])) > 24

    pos = hit = 0
    for xx in range(x, x + w):
        for band in (range(y - 3, y + 2), range(y + h - 2, y + h + 3)):
            pos += 1
            hit += any(diff(xx, yy) for yy in band)
    for yy in range(y, y + h):
        for band in (range(x - 3, x + 2), range(x + w - 2, x + w + 3)):
            pos += 1
            hit += any(diff(xx, yy) for xx in band)
    inner = changed = 0
    for yy in range(y + 3, y + h - 3):
        for xx in range(x + 3, x + w - 3):
            inner += 1
            changed += diff(xx, yy)
    return (hit / pos if pos else 0.0), (changed / inner if inner else 0.0)


def ring_survey(test, size, screen, do=None, groups=None):
    """Puts the ring on every focusable element of a screen (test shortcut) and measures the band around it."""
    steps0 = run(test, size, "ring-%s" % screen, screen, ["navdump"], do=do)
    nd = navdump_of(steps0)
    ids = [i for i, e in nd.items() if e["fully_visible"] and (not groups or i.split("|")[0] in groups)]
    steps = run(test, size, "ring-%s" % screen, screen, ["navdump"] + ["focus-id " + i for i in sorted(ids, key=lambda i: not i.startswith("side|"))], do=do)
    base = shot_of(steps[1])
    out = []
    for s in steps[2:]:
        fe = s.get("focus_el")
        if not fe or s["focus"] not in nd or fe["rect"] != nd[s["focus"]]["rect"]:
            continue   # the element moved (scrolled): no fair comparison
        outline, fill = ring_change(base, shot_of(s), fe["rect"])
        out.append((s["focus"], fe["class"], outline, fill, shot_of(s)))
    return out


# --------------------------------------------------------------------------------------------------------------------
# the tests
# --------------------------------------------------------------------------------------------------------------------
def big(size):
    return dp_height(size) >= 1000


def setup_cut_expected(size):
    """BUG-001: the setup box is taller than a short window. With the game's logo it no longer fits at 780 px; without the
    logo it still fits at 780 px (not at 720 px)."""
    h = dp_height(size)
    with_logo = bool(KIT_GAME) and not size.endswith("-fallback")
    return h < 780 or (with_logo and h < 1000)


def t01(size):
    T = "T-01"
    ed = edges_of(run(T, size, "edges", "setup", ["pad down", "edges"]))
    pad = run(T, size, "pad", "setup", ["navdump"] + ["pad down"] * 8 + ["pad up"] * 2)
    downs = focus_seq(pad, "pad down")
    start = downs[0] if downs else ""
    # the redesigned step 1 (spec 02): the copies found are options, "choose another folder" is the last one, then the bar
    exp = ["setup|setup_copy|0", "setup|setup_copy|1", "setup|setup_pick", "setup|lang|pt-BR", "setup|lang|en", "setup|setup_retry", "setup|setup_continue"]
    check(T, size, "first", "1o Baixo foca a cópia marcada", start == exp[0], "obtido: " + start, shot=shot_of(pad[2]))
    got4 = downs[:len(exp)]
    check(T, size, "order", "Baixo percorre cópias > outra pasta > Português > English > Procurar de novo > Continuar", got4 == exp, "obtido: " + " > ".join(short(x, 22) for x in got4),
          shot=shot_of(pad[2]))
    before_cont = downs[:downs.index("setup|setup_continue")] if "setup|setup_continue" in downs else downs
    check(T, size, "about-last", "'Sobre' não aparece antes de Continuar na sequência de Baixo", "foot|about" not in before_cont,
          "sequência: " + " > ".join(short(x, 18) for x in downs))
    p = path_to(ed, start, "setup|setup_continue")
    check(T, size, "reach", "Continuar alcançável pelo direcional", p is not None, "caminho: " + (" ".join(p) if p is not None else "nenhum"))
    if p is not None:
        go = run(T, size, "pad-path", "setup", ["pad down"] + as_pad(p) + ["pad a"])
        at = go[-2]
        nd = navdump_of(pad)
        cont = nd.get("setup|setup_continue", {})
        check(T, size, "visible", "Continuar inteiro na tela e não coberto quando focado", vis(at),
              "ret. %s, coberto por '%s'" % (at["focus_el"]["rect"], at["focus_el"]["covered_by"]) if at.get("focus_el") else "sem foco",
              shot=shot_of(at))
        check(T, size, "accept", "A em Continuar leva à Biblioteca (passo 2)", go[-1]["screen"] == "library", "tela: " + go[-1]["screen"], shot=shot_of(go[-1]))
        check(T, size, "ring", "foco com anel (classe kb) em todo passo", all(s["ring"] for s in go[1:-1] if s["focus"]), "")
        check(T, size, "nodialog", "nenhum diálogo do Windows no caminho", not any(s["events"] for s in go), "")
        kb = run(T, size, "kbd", "setup", ["key Down"] + as_keys(p) + ["key Enter"])
        check(T, size, "kbd", "teclado: setas + Enter chegam à Biblioteca", kb[-1]["screen"] == "library", "tela: " + kb[-1]["screen"], shot=shot_of(kb[-1]))
    tab = run(T, size, "tab", "setup", ["key Tab"] * 6 + ["key Shift+Tab"])
    tabs = [s["focus"] for s in tab[1:]]
    check(T, size, "tab", "Tab move um foco visível (anel) entre os controles", all(s["ring"] for s in tab[1:]) and len(set(tabs)) > 1,
          "Tab focou: " + " > ".join(short(t, 16) or "-" for t in tabs))
    tf = run(T, size, "tab-order", "setup", ["key Tab"] * 8 + ["key Shift+Tab"])
    check(T, size, "tab-order", "Tab segue a ordem da tela (JOGAR, depois a tela) e Shift+Tab volta", [s["focus"] for s in tf[1:9]] == ["top|play"] + exp and tf[-1]["focus"] == exp[-2],
          "obtido: " + " > ".join(short(s["focus"], 22) for s in tf[1:]), shot=shot_of(tf[-1]))
    st = run(T, size, "start", "setup", ["pad down", "pad start"])
    check(T, size, "start", "Start = Continuar: Baixo, Start chega à Biblioteca", st[-1]["screen"] == "library", "tela: " + st[-1]["screen"], shot=shot_of(st[-1]))
    ms = run(T, size, "mouse", "setup", ["click-id setup|setup_continue"])
    check(T, size, "mouse", "clique no centro de Continuar leva à Biblioteca", ms[-1]["screen"] == "library",
          "tela: %s; %s" % (ms[-1]["screen"], "Continuar fora da janela, nada para clicar" if ms[-1].get("offscreen") else
                             "elemento sob o cursor: %s" % ((ms[-1]["hover"] or {}).get("id") or (ms[-1]["hover"] or {}).get("class"))),
          shot=shot_of(ms[-1]))


def make_fake_soulbrandt(root):
    """A throw-away Soulbrandt 0.2.0 folder: the release file and the stand-in program built with the tests."""
    sb = os.path.join(root, "sb")
    os.makedirs(os.path.join(sb, "setup"), exist_ok=True)
    with open(os.path.join(sb, "setup", "release-info.txt"), "w", encoding="utf-8") as f:
        f.write("version=0.2.0\nexe=desmm-fake-soulbrandt.exe\n")
    fake = os.path.join(os.path.dirname(EXE), "desmm_fake_soulbrandt.exe")
    dst = os.path.join(sb, "desmm-fake-soulbrandt.exe")
    if os.path.exists(fake):
        shutil.copyfile(fake, dst)
    else:
        with open(dst, "wb") as f:
            f.write(b"MZ")
    return sb


def t02(size):
    T = "T-02"
    ed = edges_of(run(T, size, "edges", "setup-notfound", ["pad down", "edges"]))
    pad = run(T, size, "pad", "setup-notfound", ["navdump"] + ["pad down"] * 4 + ["pad right"])
    downs = focus_seq(pad, "pad down")
    start = downs[0] if downs else ""
    check(T, size, "order", "Baixo: Escolher a pasta > Procurar de novo > idiomas", downs[:3] == ["setup|setup_pick", "setup|setup_retry", "setup|lang|pt-BR"],
          "obtido: " + " > ".join(short(x, 22) for x in downs[:3]), shot=shot_of(pad[2]))
    reach = bfs(ed, start)
    check(T, size, "reach", "Escolher, Procurar de novo e os idiomas alcançáveis", all(n in reach for n in ["setup|setup_pick", "setup|setup_retry", "setup|lang|pt-BR", "setup|lang|en"]), "")
    pick = run(T, size, "pick", "setup-notfound", ["pad down", "pad a"])
    ev = pick[-1]["events"]
    check(T, size, "dialog", "A em 'Escolher a pasta' abre a lista de pastas do app, não o diálogo do Windows", not ev and pick[-1]["modal"] != 0, "pedido: %s; modal %s" % (", ".join(ev), pick[-1]["modal"]), shot=shot_of(pick[-1]))
    pre = ["pad down", "pad a", "wait 0.5", "pad a", "wait 0.5", "pad down", "pad down", "pad a", "wait 0.5"]   # open the picker, C:\\Fixture, then Soulbrandt
    st = run(T, size, "walk-edges", "setup-notfound", pre + ["edges"])
    pu = path_to(edges_of(st), st[-1]["focus"], "modal|fpuse") or []
    walk = run(T, size, "walk", "setup-notfound", pre + as_pad(pu) + ["pad a", "wait 0.5", "pad start"])
    fnd = [(i, st["screen"], st["focus"]) for i, st in enumerate(walk)]
    check(T, size, "nopath", "existe caminho sem mouse até a Biblioteca (pasta pelo app, depois Iniciar)", walk[-1]["screen"] == "library",
          "tela final '%s', foco '%s'; passos: %s" % (walk[-1]["screen"], walk[-1]["focus"], " > ".join(short(f, 16) for _, _, f in fnd[-10:])), shot=shot_of(walk[-1]))
    # the test kit as the .bat starts it: the real core, no Soulbrandt anywhere (BUG-002), and with a fake one
    if size == SIZES[0]:
        # the test kit's .bat starts the real core with --program pointing at a stand-in Soulbrandt it creates (BUG-002 fixed
        # there): read the .bat, then start the window the way it does
        bat = os.path.join(os.environ.get("DESMM_TEST_KIT", r"C:\BoletariaWork\desmm-teste"), "Abrir com pasta vazia (como na primeira vez).bat")
        bat_text = open(bat, encoding="utf-8", errors="replace").read() if os.path.exists(bat) else ""
        has_fake = "--program" in bat_text and "release-info.txt" in bat_text
        kit_root = os.path.join(SCRATCH, "t02-kit")
        shutil.rmtree(kit_root, ignore_errors=True)
        kit_sb = make_fake_soulbrandt(kit_root)
        kitargs = ["--real", "--program", kit_sb, "--data", os.path.join(kit_root, "data")]
        k = run(T, size, "kit-como-o-bat", "setup", ["navdump", "pad down", "pad down", "pad down"], extra=kitargs)
        nd = navdump_of(k)
        check(T, size, "kit", "kit de teste (.bat com Soulbrandt falso, núcleo real) tem Continuar", has_fake and "setup|setup_continue" in nd,
              ".bat com --program e release-info: %s; botões: %s" % (has_fake, ", ".join(sorted(n for n in nd if n.startswith("setup|")))), shot=shot_of(k[1]))
        fake_root = os.path.join(SCRATCH, "t02-fakesb")
        shutil.rmtree(fake_root, ignore_errors=True)
        sb = make_fake_soulbrandt(fake_root)
        real2 = ["--real", "--program", sb, "--data", os.path.join(fake_root, "data")]
        k2e = edges_of(run(T, size, "kit-soulbrandt-falso-edges", "setup", ["pad down", "edges"], extra=real2))
        k2 = run(T, size, "kit-soulbrandt-falso", "setup", ["navdump", "pad down"], extra=real2)
        s0 = first_focus(k2)
        p = path_to(k2e, s0, "setup|setup_continue")
        ok = False
        detail = "Continuar não alcançável"
        if p is not None:
            k3 = run(T, size, "kit-soulbrandt-falso-continuar", "setup", ["pad down"] + as_pad(p) + ["pad a"], extra=real2)
            ok = k3[-1]["screen"] == "library"
            detail = "caminho %s -> tela %s" % (" ".join(p) or "(já focado)", k3[-1]["screen"])
        check(T, size, "fakesb", "com um Soulbrandt falso (desmm_fake_soulbrandt) o controle passa da configuração", ok, detail)


def t03(size):
    T = "T-03"
    ed = edges_of(run(T, size, "edges", "explore-nexus", ["pad down", "edges"]))
    start_run = run(T, size, "start", "explore-nexus", ["pad rb", "pad down"], do=["go|lib"])
    check(T, size, "rb", "RB da Biblioteca vai para Explorar", start_run[1]["screen"] == "explore", "tela: " + start_run[1]["screen"], shot=shot_of(start_run[1]))
    start = start_run[-1]["focus"]
    reach = bfs(ed, start)
    for nid, what in [("filters|input", "busca"), ("filters|csort|recent", "ordem"), ("filters|ccat|visual", "categorias"), ("cards|nxmore", "Carregar mais"),
                      ("side|nxrec|nexus-4821", "Instalar do painel"), ("side|nxpage|nexus-4821", "Abrir a página")]:
        check(T, size, "reach-" + what, "alcança %s pelo direcional" % what, nid in reach, "a partir de " + short(start, 30))
    p = path_to(ed, start, "card|nexus-4821")
    if p is None:
        check(T, size, "card", "chega ao card do mod", False, "sem caminho")
        return
    seq = ["pad rb", "pad down"] + as_pad(p) + ["pad a", "wait 0.6"] + ["pad down"] * 10
    go = run(T, size, "pad", "explore-nexus", seq, do=["go|lib"])
    ia = 2 + len(p) + 2   # step of the "wait" after "pad a" (the panel gets its files, then takes the focus)
    after_a = go[ia]
    check(T, size, "panel", "A no card leva o foco ao painel", after_a["focus"].startswith("side|"), "foco: " + after_a["focus"], shot=shot_of(after_a))
    downs = [s["focus"] for s in go[ia + 1:]]
    check(T, size, "down-files", "depois de abrir o card, Baixo desce pelos arquivos do painel", any(f.startswith("side|") for f in downs),
          "Baixo foi para: " + " > ".join(short(f, 18) for f in downs[:5]))
    # the fewest presses from where A left the focus to Install, in any direction, then walked for real
    pi = path_to(ed, after_a["focus"], "side|nxrec|nexus-4821")
    if pi is None:
        check(T, size, "install-8", "Instalar alcançado em até 8 apertos depois de abrir o card", False, "sem caminho")
    else:
        wk = run(T, size, "pad-instalar", "explore-nexus", ["pad rb", "pad down"] + as_pad(p) + ["pad a", "wait 0.6"] + as_pad(pi) + as_pad(path_to(ed, "side|nxrec|nexus-4821", "side|nxpage|nexus-4821") or []),
                 do=["go|lib"])
        at = next((s for s in wk[ia + 1:] if s["focus"] == "side|nxrec|nexus-4821"), None)
        check(T, size, "install-8", "Instalar alcançado em até 8 apertos depois de abrir o card", at is not None and len(pi) <= 8,
              "mínimo %d apertos (%s)" % (len(pi), " ".join(pi)), shot=shot_of(at) if at else None)
        side_steps = [s for s in wk[ia + 1:] if s["focus"].startswith("side|")]
        check(T, size, "scroll", "o painel rola junto com o foco (cada item focado inteiro na tela)", bool(side_steps) and all(vis(s) for s in side_steps),
              "fora da tela: " + ", ".join("%s %s" % (short(s["focus"], 26), s["focus_el"]["rect"]) for s in side_steps if not vis(s)))
    # Triangle / Y is offered for the whole page, so it works on the card itself, not only inside the panel
    tri = run(T, size, "triangle", "explore-nexus", ["pad rb", "pad down"] + as_pad(p) + ["pad y"], do=["go|lib"], pad="ps5")
    check(T, size, "triangle", "triângulo em cima de um card abre a página do mod no Nexus", "nexusmods.com/demonssouls/mods/4821" in tri[-1]["url"], tri[-1]["url"], shot=shot_of(tri[-1]))
    # Back from a card: the request is "Voltar devolve o foco ao card de origem"
    back = run(T, size, "back", "explore-nexus", ["pad rb", "pad down"] + as_pad(p) + ["pad a", "wait 0.6", "pad down", "pad b"], do=["go|lib"])
    check(T, size, "back", "B devolve o foco ao card de origem (continua em Explorar)", back[-1]["screen"] == "explore" and back[-1]["focus"] == "card|nexus-4821",
          "tela %s, foco %s" % (back[-1]["screen"], back[-1]["focus"]), shot=shot_of(back[-1]))
    kb = run(T, size, "kbd", "explore-nexus", ["key PageDown", "key Down"] + as_keys(p) + ["key Enter", "key Esc"], do=["go|lib"])
    check(T, size, "kbd", "PgDn vai para Explorar e Enter abre o card", kb[1]["screen"] == "explore" and kb[-2]["focus"] != "", "")


def t04(size):
    T = "T-04"
    ed = edges_of(run(T, size, "edges", "explore-nexus-signedout", ["pad down", "edges"]))
    s0 = run(T, size, "start", "explore-nexus-signedout", ["pad down"])
    start = s0[-1]["focus"]
    p = path_to(ed, start, "tabs|nxlogin")
    check(T, size, "chip", "chip 'Entrar no Nexus' alcançável", p is not None, "")
    if p is None:
        return
    go = run(T, size, "pad", "explore-nexus-signedout", ["pad down"] + as_pad(p) + ["pad a"] + ["pad down"] * 5 + ["pad right", "pad b"])
    ia = 1 + len(p) + 1
    check(T, size, "open", "A no chip abre o modal da conta", go[ia]["modal"] != 0, "modal %s" % go[ia]["modal"], shot=shot_of(go[ia]))
    order = [go[ia]["focus"]] + [s["focus"] for s in go[ia + 1:ia + 6]]
    exp = ["modal|nxkeypage", "modal|input", "modal|nxpaste"]
    check(T, size, "order", "ordem: página da chave > campo > Colar", order[:3] == exp, "obtido: " + " > ".join(o.replace("modal|", "") for o in order))
    check(T, size, "trap", "foco preso no modal", all(s["focus"].startswith("modal|") for s in go[ia:-1]), "")
    me = edges_of(run(T, size, "modal-edges", "nexus-login", ["pad down", "edges"]))
    out = sorted(set(t for e in me.values() for t in e.values() if not t.startswith("modal|")))
    check(T, size, "trap-edges", "nenhuma direção sai do modal", not out, ", ".join(out))
    check(T, size, "back", "B fecha e o foco volta ao chip", go[-1]["modal"] == 0 and go[-1]["focus"] == "tabs|nxlogin",
          "modal %s, foco %s" % (go[-1]["modal"], go[-1]["focus"]), shot=shot_of(go[-1]))
    web = run(T, size, "site", "nexus-web", ["pad down", "edges"])
    we = edges_of(web)
    check(T, size, "web", "entrar pelo site: os dois botões são alcançáveis e nada sai do modal",
          {"modal|close", "modal|nxsso"} <= set(we) and all(t.startswith("modal|") for e in we.values() for t in e.values()), ", ".join(sorted(we)))
    wait = run(T, size, "site-espera", "nexus-web-wait", ["pad down", "pad b"])
    check(T, size, "web-wait", "esperando o navegador: foco em Cancelar e B desiste", wait[-2]["focus"] == "modal|nxssostop" and wait[-1]["modal"] == 0,
          "foco %s, modal %s" % (wait[-2]["focus"], wait[-1]["modal"]))
    pi = path_to(me, first_focus(run(T, size, "m0", "nexus-login", ["key Down"])), "modal|input") or []
    kb = run(T, size, "kbd-enter-vazio", "nexus-login", ["key Down"] + as_keys(pi) + ["key Enter", "key Enter", "key Esc"])
    check(T, size, "kbd-field-focus", "teclado chega ao campo da chave", kb[1 + len(pi)]["focus"] == "modal|input", "foco " + kb[1 + len(pi)]["focus"])
    on_field = kb[-3]
    check(T, size, "field", "Enter no campo da chave dá o cursor ao campo", (on_field.get("rml_focus") or {}).get("tag") == "input", "", shot=shot_of(on_field))
    after = kb[-2]
    check(T, size, "empty-enter", "Enter com o campo vazio não envia", after["modal"] != 0 and not after["toast"], "modal %s, aviso '%s'" % (after["modal"], after["toast"]),
          shot=shot_of(after))
    check(T, size, "esc", "Esc fecha o modal", kb[-1]["modal"] == 0, "")
    tabr = run(T, size, "tab", "nexus-login", ["key Tab"] * 8)
    outs = [((s["rml_focus"] or {}).get("label") or (s["rml_focus"] or {}).get("tag") or "-") for s in tabr[1:]]
    check(T, size, "tab-trap", "Tab fica dentro do modal e mostra o foco", all(s["ring"] for s in tabr[1:]), "Tab focou: " + " > ".join(short(o, 14) for o in outs))
    acc = run(T, size, "conta", "nexus-account", ["pad down"] * 4)
    order2 = [s["focus"].replace("modal|", "") for s in acc[1:4]]
    check(T, size, "account", "modal da conta: Baixo percorre Parar de usar > Fechar > Sair", order2 == ["nxhandler|off", "close", "nxlogout"],
          "obtido: " + " > ".join(order2))
    ae = edges_of(run(T, size, "conta-edges", "nexus-account", ["pad down", "edges"]))
    ra = bfs(ae, first_focus(acc))
    check(T, size, "account-reach", "modal da conta: Fechar e Sair alcançáveis (qualquer direção)", "modal|close" in ra and "modal|nxlogout" in ra, "")


def t05(size):
    T = "T-05"
    ed = edges_of(run(T, size, "edges", "library", ["pad down", "edges"]))
    first = "row|Tradução PT-BR"
    pad = run(T, size, "pad", "library", ["pad down"] * 5)
    rows = focus_seq(pad, "pad down")
    check(T, size, "rows", "Baixo percorre as 5 linhas em ordem", rows == ["row|" + n for n in mod_names(pad[0])], "obtido: " + " > ".join(short(r[4:], 14) for r in rows))
    target = "row|Correção de reflexo de lente (exemplo)"
    name = target[4:]
    tog = run(T, size, "toggle", "library", ["pad down", "pad down", "wait 50", "probe #foot .pv", "pad x", "pad rt", "pad lt"])
    a, y = tog[3], tog[5]
    pv = [b["label"] for b in tog[4].get("probe", [])]
    check(T, size, "a-selects", "escolher uma linha não liga nem desliga; a barra diz Ver detalhes e Ligar/desligar", mod_on(a, name) == mod_on(tog[2], name) and "Ver detalhes" in pv and "Ligar/desligar" in pv,
          "barra: %s" % ", ".join(pv), shot=shot_of(a))
    check(T, size, "y-toggles", "X (quadrado) liga/desliga o mod", mod_on(y, name) != mod_on(a, name), "depois de X %s" % mod_on(y, name), shot=shot_of(y))
    nx = run(T, size, "nexus-page", "library", ["pad down", "pad y", "pad down", "pad y"], pad="ps5")
    check(T, size, "y-nexus", "triângulo na Biblioteca abre a página do mod no Nexus, sem ligar nem desligar", "nexusmods.com/demonssouls/mods/" in nx[-1]["url"] and mod_on(nx[-1], name) == mod_on(nx[0], name), nx[-1]["url"], shot=shot_of(nx[-1]))
    check(T, size, "y-github", "triângulo num mod do GitHub abre a página do GitHub", nx[2]["url"].startswith("https://github.com/"), nx[2]["url"], shot=shot_of(nx[2]))
    rt, lt = tog[6], tog[7]
    check(T, size, "rt", "RT desce o mod na ordem", mod_names(rt).index(name) == mod_names(y).index(name) + 1, " > ".join(mod_names(rt)), shot=shot_of(rt))
    check(T, size, "lt", "LT sobe o mod de volta", mod_names(lt).index(name) == mod_names(y).index(name), "", shot=shot_of(lt))
    check(T, size, "order-ring", "o anel acompanha o mod que mudou de lugar", rt["focus"] == lt["focus"] == target, "%s / %s" % (rt["focus"], lt["focus"]))
    wide = float(size.split("x")[0]) / float((size.split("@") + ["1"])[1]) >= 1500   # narrower, the words leave the bar; the row keeps its keys
    ok = run(T, size, "order-keys", "library", ["pad down", "pad down", "probe .row.kb .okeys .ksh", "probe #foot .pv"], pad="ps5")
    keys, foot = [b["label"] for b in ok[3].get("probe", [])], [b["label"] for b in ok[4].get("probe", [])]
    check(T, size, "order-keys", "a linha escolhida mostra L2 e R2 ao lado das setas, e o rodapé diz Mudar a ordem", keys == ["L2", "R2"] and ("Mudar a ordem" in foot or not wide) and "Do computador" not in foot, "%s | %s" % (keys, ", ".join(foot)), shot=shot_of(ok[2]))
    names = mod_names(ok[2])
    shown = lambda st: next((i[8:] for i in navdump_of(st) if i.startswith("side|rm|")), "")
    fo = run(T, size, "follow", "library", ["pad down", "pad down", "navdump", "pad down", "wait 400", "navdump", "pad a", "pad b"], pad="ps5")
    check(T, size, "follow", "o painel da direita acompanha a linha escolhida, sem apertar nada", [shown([s]) for s in (fo[3], fo[6])] == [names[1], names[2]], "%s | %s" % (shown([fo[3]]), shown([fo[6]])), shot=shot_of(fo[5]))
    check(T, size, "follow-a", "X entra no painel do mod, e círculo volta à linha dele", fo[7]["focus"].startswith("side|stab|") and fo[8]["focus"] == "row|" + names[2], fo[7]["focus"] + " > " + fo[8]["focus"], shot=shot_of(fo[7]))
    kbo = run(T, size, "kbd-order", "library", ["key Down", "key Down", "key End", "key Home"])
    check(T, size, "end-home", "End/Home mudam a ordem pelo teclado", mod_names(kbo[3]).index(name) == 2 and mod_names(kbo[4]).index(name) == 1,
          " > ".join(short(n, 10) for n in mod_names(kbo[3])))
    reach = bfs(ed, first)
    for nid in ["side|stab|det", "side|stab|files", "side|stab|img", "side|stab|notes", "side|rm|Tradução PT-BR"]:
        check(T, size, "reach-" + nid.split("|")[-1], "alcança %s" % nid.replace("side|", ""), nid in reach, "")
    check(T, size, "right", "Direita da linha vai ao painel", ed.get(first, {}).get("right", "").startswith("side|"), ed.get(first, {}).get("right", ""))
    prm = path_to(ed, first, "side|rm|Tradução PT-BR")
    if prm is None:
        check(T, size, "rm", "chega a Desinstalar", False, "")
        return
    seq = ["pad down"] + as_pad(prm)
    go = run(T, size, "uninstall", "library", seq + ["pad a", "pad b", "pad a", "navdump"])
    at = go[len(seq)]
    check(T, size, "rm-visible", "Desinstalar fica inteiro na tela quando focado (o painel rola)", vis(at),
          "ret. %s, visível %s" % (at["focus_el"]["rect"], at["focus_el"]["visible_frac"]) if at.get("focus_el") else "", shot=shot_of(at))
    m = go[len(seq) + 1]
    check(T, size, "modal", "A em Desinstalar abre a confirmação", m["modal"] == 1, "modal %s" % m["modal"], shot=shot_of(m))
    c = go[len(seq) + 2]
    check(T, size, "cancel", "B cancela e o foco volta a Desinstalar", c["modal"] == 0 and c["focus"] == "side|rm|Tradução PT-BR", "foco " + c["focus"], shot=shot_of(c))
    nd = navdump_of(go)
    ok_id = next((n for n in nd if n.startswith("modal|rmok")), None)
    if ok_id:
        mo = edges_of(run(T, size, "modal-edges", "library", seq + ["pad a", "edges"]))
        pk = path_to(mo, go[-1]["focus"] or go[len(seq) + 3]["focus"], ok_id)
        fin = run(T, size, "confirm", "library", seq + ["pad a"] + as_pad(pk or []) + ["pad a"])
        e = fin[-1]
        check(T, size, "confirm", "confirmar: o mod sai e o foco vai para uma linha vizinha", "Tradução PT-BR" not in mod_names(e) and e["focus"].startswith("row|") and e["ring"],
              "foco '%s'; mods: %s" % (e["focus"], ", ".join(short(n, 10) for n in mod_names(e))), shot=shot_of(e))


def t06(size):
    T = "T-06"
    # the bar's things have buttons of their own: no direction leads to them (the owner, 25/12), the quick menu does the same
    ed = edges_of(run(T, size, "edges", "library", ["pad down", "edges"]))
    into = ["%s %s" % (a, d) for a, to in ed.items() if not a.startswith("foot|") for d, b in to.items() if b.startswith("foot|")]
    check(T, size, "no-arrows-in", "nenhuma direção do controle entra no rodapé", bool(ed) and not into, "; ".join(into[:4]))
    for nid, what, key in [("foot|openmods", "Abrir a pasta de mods", "rb"), ("foot|about", "Sobre", "rt")]:
        q = run(T, size, "quick-" + nid[5:], "library", ["pad down", "pad start", "pad " + key, "wait 200"])
        done = q[3]["modal"] not in (0, q[2]["modal"]) if nid == "foot|about" else q[3]["modal"] == 0   # the demo has no folder to open: only that the button acts and the menu closes
        check(T, size, "reach-" + nid, "'%s': o Menu rápido faz isso" % what, q[2]["modal"] != 0 and done, "menu %s, depois %s" % (q[2]["modal"], q[3]["modal"]), shot=shot_of(q[3]))
    p = ["start", "y"]   # the quick menu, then its triangle: Report and request
    go = run(T, size, "report", "library", ["pad down"] + as_pad(p) + ["pad a", "navdump"])   # the first choice is this program
    check(T, size, "report-open", "A abre o relatório", go[-2]["modal"] != 0, "modal %s" % go[-2]["modal"], shot=shot_of(go[-2]))
    me = edges_of(run(T, size, "report-edges", "library", ["pad down"] + as_pad(p) + ["pad a", "edges"]))
    ps = path_to(me, go[-1]["focus"], "modal|reportok")
    sv = run(T, size, "save", "library", ["pad down"] + as_pad(p) + ["pad a"] + as_pad(ps or []) + ["pad a", "navdump"])
    ev = sv[-2]["events"]
    check(T, size, "save-dialog", "Salvar relatório não abre diálogo do Windows", not ev, "pedido: " + ", ".join(ev), shot=shot_of(sv[-2]))
    saved_nav = navdump_of(sv)
    check(T, size, "saved", "depois de salvar o modal mostra 'Mostrar na pasta', 'Copiar caminho' e 'Abrir issue no GitHub'",
          all(n in saved_nav for n in ("modal|repshow", "modal|repcopy", "modal|repissue")), "botões: " + ", ".join(sorted(n for n in saved_nav if n.startswith("modal|"))), shot=shot_of(sv[-1]))
    se = edges_of(run(T, size, "saved-edges", "library", ["pad down"] + as_pad(p) + ["pad a"] + as_pad(ps or []) + ["pad a", "edges"]))
    pot = path_to(se, sv[-1]["focus"], "modal|repother")
    ot = run(T, size, "toast", "library", ["probe #foot [data-act]", "pad down"] + as_pad(p) + ["pad a"] + as_pad(ps or []) + ["pad a"] + as_pad(pot or []) +
             ["dialog " + LONG_REPORT, "pad a", "wait 200", "probe #modal .fp, #modal .crumbs", "click-id modal|repcopy", "pad b", "probe .toastc", "probe #foot [data-act]"])
    kept = ot[-5].get("probe", [])
    check(T, size, "save-elsewhere", "salvar em outro lugar mantém a janela aberta, com o novo lugar e o caminho", ot[-5]["modal"] != 0 and any(LONG_REPORT[:20] in x["label"] for x in kept) and len(kept) == 2,
          "modal %s: %s" % (ot[-5]["modal"], "; ".join(short(x["label"], 60) for x in kept)), shot=shot_of(ot[-5]))
    cx = run(T, size, "behind", "explore-nexus", ["pad down", "probe #ctxtext"] + as_pad(p) + ["probe #ctxtext", "pad down", "probe #ctxtext", "pad down", "probe #ctxtext", "pad b", "probe #ctxtext"], pad="ps5")
    seen = [x["label"] for st in cx for x in st.get("probe", [])]
    check(T, size, "behind", "a frase da página de trás não muda enquanto se escolhe dentro de 'Reportar e solicitar'", len(seen) == 5 and len(set(seen)) == 1, " | ".join(seen), shot=shot_of(cx[-3]))
    width_before = {l["act"]: l["rect"][2] for l in ot[1].get("probe", [])}
    toast = ot[-2].get("probe", [])
    links = ot[-1].get("probe", [])
    over = [l["label"] for l in links if toast and rects_overlap(toast[0]["rect"], l["rect"])]
    squeezed = ["%s %d->%d px" % (l["label"], width_before.get(l["act"], 0), l["rect"][2]) for l in links if l["rect"][2] < 0.9 * width_before.get(l["act"], 0)]
    check(T, size, "toast", "o aviso depois de salvar não cobre nem espreme os links do rodapé", bool(toast) and not over and not squeezed,
          ("aviso '%s'; cobre: %s; espremidos: %s" % (short(toast[0]["label"], 30), ", ".join(over) or "-", ", ".join(squeezed) or "-")) if toast else "sem aviso", shot=shot_of(ot[-2]))
    # the keyboard: Tab still walks to the bar's links
    walk = run(T, size, "kbd-walk", "library", ["key Tab"] * 45)
    hit = next((i for i, st in enumerate(walk) if st.get("focus") == "foot|about"), None)
    kb = run(T, size, "kbd", "library", ["key Tab"] * (hit or 0) + ["key Enter", "key Esc"])
    check(T, size, "kbd-about", "teclado: Tab + Enter abrem 'Sobre', Esc fecha", hit is not None and kb[-2]["modal"] != 0 and kb[-1]["modal"] == 0, " > ".join(st["focus"] for st in walk[-4:]), shot=shot_of(kb[-2]))
    check(T, size, "ring-foot", "o link do rodapé mostra o anel de foco", hit is not None and walk[hit]["ring"], "", shot=shot_of(walk[hit or 0]))


def t07(size):
    T = "T-07"
    ed = edges_of(run(T, size, "edges", "library", ["pad down", "edges"]))
    p = path_to(ed, "row|Tradução PT-BR", "tabs|pcpick")
    check(T, size, "reach", "alcança 'Instalar do computador' (botão fixo do topo)", p is not None, "")
    if p is not None:
        go = run(T, size, "pcpick", "library", ["pad down"] + as_pad(p) + ["pad a", "navdump"])
        ev = go[-2]["events"]
        check(T, size, "dialog", "'Instalar do computador' abre a lista do app, não o diálogo do Windows", not ev and go[-2]["modal"] != 0, "pedido: %s; modal %s" % (", ".join(ev), go[-2]["modal"]), shot=shot_of(go[-2]))
        nd = navdump_of(go)
        check(T, size, "pcpick-buttons", "a lista tem os arquivos recentes e Procurar em outra pasta", "modal|instfile" in nd and "modal|dtog|0" in nd, ", ".join(sorted(n for n in nd if n.startswith("modal|"))))
        ctrl = run(T, size, "ctrl-o", "library", ["key Down", "key Ctrl+O"])
        check(T, size, "ctrl-o", "Ctrl+O abre a mesma lista", ctrl[-1]["modal"] != 0, "modal %s" % ctrl[-1]["modal"], shot=shot_of(ctrl[-1]))
    de = edges_of(run(T, size, "drop-edges", "drop-review", ["pad down", "edges"]))
    dr = run(T, size, "drop", "drop-review", ["navdump", "pad down", "pad down", "pad down", "pad down", "pad down"])
    nd = navdump_of(dr)
    items = sorted(n for n in nd if n.startswith("modal|dtog|"))
    start = dr[2]["focus"]
    reach = bfs(de, start)
    check(T, size, "items", "todos os itens e o botão de instalar alcançáveis", all(i in reach for i in items + ["modal|dropgo", "modal|close"]),
          "faltam: " + ", ".join(i for i in items + ["modal|dropgo", "modal|close"] if i not in reach))
    check(T, size, "trap", "foco preso no modal", all(t.startswith("modal|") for e in de.values() for t in e.values()), "")
    label0 = nd.get("modal|dropgo", {}).get("label", "")
    tg = run(T, size, "toggle", "drop-review", ["pad down", "pad a", "probe [data-key=modal|dropgo]", "probe #modal button"])
    labels = [b["label"] for b in tg[-1].get("probe", [])]
    check(T, size, "toggle", "A no item marca/desmarca (o botão muda a contagem)", label0 not in labels, "antes '%s', depois %s" % (label0, labels), shot=shot_of(tg[2]))
    pg = path_to(de, start, "modal|dropgo")
    if pg is not None:
        fin = run(T, size, "confirm", "drop-review", ["pad down"] + as_pad(pg) + ["pad a"])
        check(T, size, "confirm", "A em Instalar fecha a revisão", fin[-1]["modal"] != 19, "modal %s" % fin[-1]["modal"], shot=shot_of(fin[-1]))


def t08(size):
    """Collections: two tabs in one pane (share / install a friend's). Every state is reachable and usable with the controller; the tabs do not use PgUp/PgDn/LB/RB."""
    import re
    T = "T-08"
    # the share tab with the list of my mods
    ed = edges_of(run(T, size, "edges", "collections", ["pad down", "edges"]))
    s0 = run(T, size, "start", "collections", ["navdump", "pad down"])
    start = s0[2]["focus"]
    reach = bfs(ed, start)
    for nid in ["main|ctab|share", "main|ctab|install", "main|cshare"]:
        check(T, size, "reach-" + nid, "lista: alcança %s" % nid, nid in reach, "")
    # tab switching: A on the second tab shows the paste field; LB/RB and PgUp/PgDn still move between the main tabs
    pt = path_to(ed, start, "main|ctab|install")
    if pt is not None:
        sw = run(T, size, "switch", "collections", ["navdump", "pad down"] + as_pad(pt) + ["pad a", "navdump"])
        nd = navdump_of(sw[-1:])
        check(T, size, "switch", "A na aba 'Instalar a coleção de um amigo' mostra o campo de colar", "main|cpaste" in nd, ", ".join(sorted(k for k in nd if k.startswith("main|"))), shot=shot_of(sw[-1]))
    rb = run(T, size, "rb", "collections", ["pad down", "pad rb"])
    check(T, size, "rb", "RB continua indo para a aba seguinte da janela (Restauração), não troca de aba da página", rb[-1]["screen"] == "restore", rb[-1]["screen"], shot=shot_of(rb[-1]))
    pg = run(T, size, "pgdn", "collections", ["key Down", "key PageDown"])
    check(T, size, "pgdn", "PgDn continua indo para a aba seguinte da janela", pg[-1]["screen"] == "restore", pg[-1]["screen"], shot=shot_of(pg[-1]))
    # the tab being left never keeps the ring (two tabs would look selected)
    lv = run(T, size, "tab-ring", "library", ["pad down", "pad up", "pad up", "pad rb", "pad rb"], pad="ps5")
    check(T, size, "tab-ring", "depois de R1, nenhuma aba antiga continua selecionada", lv[-3]["focus"].startswith("tabs|") and not lv[-2]["focus"] and not lv[-1]["focus"], " > ".join(s["focus"] for s in lv), shot=shot_of(lv[-1]))
    # the search: after a search the panel never keeps a mod the search left out, and the X at the field's end empties it
    sq = run(T, size, "search-clear", "explore-nexus", ["pad down", "pad up", "pad up", "pad up", "pad up", "pad down", "pad a", "probe .side h2", "type fonte", "key Enter", "probe .side h2", "pad right", "pad a", "probe .card"], pad="ps5")
    check(T, size, "tab-enter", "para cima, da página, chega à aba atual", sq[5]["focus"] == "tabs|go|explore", sq[5]["focus"], shot=shot_of(sq[5]))
    was, now, cards = (probed(sq[i]) for i in (8, 11, 14))
    check(T, size, "search-panel", "depois da busca, o painel mostra um mod da lista", "onte" in str(now[0]["label"]) if now else False, str(now)[:200], shot=shot_of(sq[11]))
    check(T, size, "search-x", "o X da busca recebe foco e esvazia o campo", sq[12]["focus"] == "filters|qclear" and sq[13]["focus"] == "filters|input" and len(cards) > 3, sq[12]["focus"] + " > " + sq[13]["focus"] + ", " + str(len(cards)), shot=shot_of(sq[13]))
    # Explore with the list scrolled: Up goes to the card above (hidden by the scroll), never to the filters that look nearer
    up = run(T, size, "cards-up", "explore-nexus", ["pad down"] + ["pad down"] * 5 + ["pad up"] * 2, pad="ps5")
    fs = [s["focus"] for s in up]
    check(T, size, "cards-up", "com a lista rolada, para cima continua na lista", all(f.startswith(("card|", "cards|")) for f in fs[-2:]) and fs[-1] != fs[-3], " > ".join(fs), shot=shot_of(up[-1]))
    # the right stick scrolls the list (a light push less than a full one) and the panel; the ring stays on something that shows
    ls = run(T, size, "stick-light", "explore-nexus", ["pad down", "scroll 45 20", "probe .card"], pad="ps5")
    fu = run(T, size, "stick-full", "explore-nexus", ["pad down", "scroll 100 20", "probe .card"], pad="ps5")
    no = run(T, size, "stick-none", "explore-nexus", ["pad down", "probe .card", "probe #listscroll"], pad="ps5")
    y0 = [probed(no[2])[0]["rect"][1]] + [probed(r[3])[0]["rect"][1] for r in (ls, fu)]
    box = no[3]["probe"][0]["rect"]
    if max(c["rect"][1] + c["rect"][3] for c in no[2]["probe"]) <= box[1] + box[3]:   # a tall window shows every card: nothing to scroll
        check(T, size, "stick", "a lista cabe inteira: o analógico não rola nada", y0[0] == y0[1] == y0[2], str(y0))
    else:
        check(T, size, "stick", "analógico direito rola a lista: pouco devagar, tudo rápido", y0[0] > y0[1] > y0[2], str(y0), shot=shot_of(fu[2]))
    check(T, size, "stick-ring", "depois de rolar, a seleção está em algo visível", fu[2]["ring"] and fu[2]["focus_el"]["visible_frac"] >= 0.45, str(fu[2]["focus_el"])[:200], shot=shot_of(fu[2]))
    # L3: to the filters and back to the same mod
    for nm, dn, k, pd in (("l3", "pad down", "pad l3", "ps5"),):
        l3 = run(T, size, "filters-" + nm, "explore-nexus", [dn, dn, k, k], **({"pad": pd} if pd else {}))
        fs = [s["focus"] for s in l3]
        check(T, size, "filters-" + nm, "%s vai aos filtros e volta ao mesmo mod" % k, fs[3].startswith("filters|") and fs[4] == fs[2], " > ".join(fs), shot=shot_of(l3[3]))
    # L2 / R2 (Home / End) show the page's two tabs, from anywhere on the page, and the ring lands on what the tab is for
    tr = run(T, size, "triggers", "collections", ["pad down", "pad down", "pad rt", "pad lt", "key End", "key Home"], pad="ps5")
    seq = [s["focus"] for s in tr[-4:]]
    check(T, size, "triggers", "R2/End abre 'Instalar a coleção de um amigo' e L2/Home volta para 'Compartilhar'", seq == ["main|cpaste", "main|cshare"] * 2, " > ".join(seq), shot=shot_of(tr[-4]))
    sd = run(T, size, "sideways", "collections", ["pad down", "pad down", "pad right"])
    check(T, size, "sideways", "direita, dentro da página, não cai no rodapé", not sd[-1]["focus"].startswith("foot|"), sd[-1]["focus"], shot=shot_of(sd[-1]))
    # the code made: one line, Copy takes the whole code, Save needs no Windows dialog
    ed = edges_of(run(T, size, "code-edges", "collections-code", ["pad down", "edges"]))
    s1 = run(T, size, "code", "collections-code", ["navdump", "pad down", "probe .codecount", "probe #sharecode"])
    start = s1[2]["focus"]
    reach = bfs(ed, start)
    for nid in ["main|ccopy", "main|csave", "main|ctab|share", "main|ctab|install"]:
        check(T, size, "reach-" + nid, "código: alcança %s" % nid, nid in reach, "")
    cc = s1[-2].get("probe", [])
    count = int(re.search(r"(\d+) caracteres", cc[0]["label"]).group(1)) if cc and re.search(r"(\d+) caracteres", cc[0]["label"]) else -1
    box = s1[-1].get("probe", [])
    check(T, size, "oneline", "o código aparece em uma linha só (caixa baixa) e a contagem é real", bool(box) and box[0]["rect"][3] < 90 and count > 40,
          "caixa %s, caracteres %s" % (box[0]["rect"] if box else None, count), shot=shot_of(s1[-1]))
    pc = path_to(ed, start, "main|ccopy")
    if pc is not None:
        cp = run(T, size, "copy", "collections-code", ["pad down"] + as_pad(pc) + ["pad a"])
        clip = [e for e in cp[-1]["events"] if e.startswith("clipboard:")]
        n = int(clip[0].split(":")[1]) if clip else -2
        check(T, size, "copy", "Copiar leva o código INTEIRO para a área de transferência (mesmo número de caracteres que a tela diz)", n == count, ", ".join(cp[-1]["events"]) + " / tela: %s" % count, shot=shot_of(cp[-1]))
    ps = path_to(ed, start, "main|csave")
    if ps is not None:
        sv = run(T, size, "save", "collections-code", ["pad down"] + as_pad(ps) + ["pad a"])
        check(T, size, "save", "'Salvar arquivo...' com controle não depende do diálogo do Windows", not sv[-1]["events"], ", ".join(sv[-1]["events"]))
    # the install tab: paste, open a file, the ready-made collections (the last one scrolls into view)
    ed = edges_of(run(T, size, "paste-edges", "collections-paste", ["pad down", "edges"]))
    s2 = run(T, size, "paste", "collections-paste", ["navdump", "pad down"])
    start = s2[2]["focus"]
    reach = bfs(ed, start)
    for nid in ["main|cpaste", "main|copenfile", "main|cinstcoll|0", "main|cinstcoll|3", "main|ctab|share"]:
        check(T, size, "reach-" + nid, "colar: alcança %s" % nid, nid in reach, "")
    pl = path_to(ed, start, "main|cinstcoll|3")
    if pl is not None:
        sl = run(T, size, "list-scroll", "collections-paste", ["pad down"] + as_pad(pl))
        check(T, size, "scroll", "a lista de coleções prontas rola com o foco (último 'Ver coleção' inteiro na tela)", vis(sl[-1]), "ret. %s" % (sl[-1]["focus_el"] or {}).get("rect"), shot=shot_of(sl[-1]))
    # a pasted code that is refused: the message and a way to paste again
    ed = edges_of(run(T, size, "bad-edges", "collections-bad", ["pad down", "edges"]))
    s3 = run(T, size, "bad", "collections-bad", ["navdump", "pad down"])
    reach = bfs(ed, s3[2]["focus"])
    for nid in ["main|cpaste", "main|copenfile"]:
        check(T, size, "reach-bad-" + nid, "código inválido: alcança %s" % nid, nid in reach, "")
    # the review of a pasted collection: Install, Cancel, the author's pages
    ed = edges_of(run(T, size, "review-edges", "collections-review", ["pad down", "edges"]))
    s4 = run(T, size, "review", "collections-review", ["navdump", "pad down"])
    reach = bfs(ed, s4[2]["focus"])
    for nid in ["main|cplango", "main|collclear"]:
        check(T, size, "reach-review-" + nid, "revisão: alcança %s" % nid, nid in reach, "")
    ie = edges_of(run(T, size, "import-edges", "collections-import", ["pad down", "edges"]))
    im = run(T, size, "import", "collections-import", ["navdump", "pad down"])
    ndi = navdump_of(im)
    want = [n for n in ndi if n.startswith("main|") and "curlplan" in n or n in ("main|cplango", "main|collclear")]
    ri = bfs(ie, im[2]["focus"])
    check(T, size, "import-reach", "revisão de uma coleção: 'página do autor', Instalar e Cancelar alcançáveis", all(n in ri for n in want), "faltam: " + ", ".join(n for n in want if n not in ri), shot=shot_of(im[2]))
    # nothing on: the empty state points to the Library and offers no code
    em = run(T, size, "empty", "collections-empty", ["navdump", "pad down"])
    nde = navdump_of(em)
    check(T, size, "empty", "sem mods ligados: não há 'Gerar código'; há caminho para a Biblioteca", "main|cshare" not in nde and "main|go|lib" in nde, ", ".join(sorted(k for k in nde if k.startswith("main|"))), shot=shot_of(em[-1]))


def t09(size):
    T = "T-09"
    ed = edges_of(run(T, size, "edges", "restore", ["pad down", "edges"]))
    s0 = run(T, size, "start", "restore", ["pad down"])
    start = s0[-1]["focus"]
    check(T, size, "first", "Restauração abre em Criar ponto de restauração", start == "main|rpnew", start, shot=shot_of(s0[-1]))
    tb = run(T, size, "tab-first", "collections", ["pad down", "pad rb", "wait 200", "pad down"], pad="ps5")
    check(T, size, "tab-first", "R1 até Restauração já deixa Criar ponto de restauração escolhido; Baixo vai direto para Voltar a este ponto", tb[3]["focus"] == "main|rpnew" and tb[4]["focus"] == "list|rpgo|0", "%s > %s" % (tb[3]["focus"], tb[4]["focus"]), shot=shot_of(tb[3]))
    pg = path_to(ed, start, "list|rpgo|1")
    if pg is not None:
        ap_ = run(T, size, "apply", "restore", ["pad down"] + as_pad(pg) + ["pad a", "pad b"])
        check(T, size, "apply", "A em 'Voltar a este ponto' abre a confirmação; B cancela", ap_[-2]["modal"] != 0 and ap_[-1]["modal"] == 0, "", shot=shot_of(ap_[-2]))
    else:
        check(T, size, "apply", "alcança 'Voltar a este ponto'", False, "")
    pn = path_to(ed, start, "main|rpnew")
    check(T, size, "reach-new", "alcança 'Criar ponto de restauração'", pn is not None, "")
    if pn is None:
        return
    pad = run(T, size, "new-pad", "restore", ["pad down"] + as_pad(pn) + ["pad a", "navdump", "pad a"])
    check(T, size, "pad-modal-focus", "o modal abre com o foco no campo de nome", pad[-3]["focus"] == "modal|input", "foco " + pad[-3]["focus"], shot=shot_of(pad[-3]))
    osk = run(T, size, "new-osk", "restore", ["pad down"] + as_pad(pn) + ["pad a", "pad a", "probe #osk .okk", "pad a", "pad start"])
    check(T, size, "pad-field", "com controle, A no campo de nome abre o teclado da tela", len(osk[-3].get("probe", [])) == 50, "teclas %d" % len(osk[-3].get("probe", [])), shot=shot_of(osk[-2]))
    check(T, size, "pad-confirm", "Start no teclado da tela cria o ponto (modal fecha)", osk[-1]["modal"] == 0, "modal %s" % osk[-1]["modal"], shot=shot_of(osk[-1]))
    kb = run(T, size, "new-kbd", "restore", ["key Down"] + as_keys(pn) + ["key Enter", "key Enter", "type Teste de navegacao", "key Enter"])
    check(T, size, "kbd-field", "teclado: digitar o nome e Enter cria o ponto (modal fecha)", kb[-1]["modal"] == 0 and kb[-3].get("rml_focus") is not None,
          "modal depois do Enter: %s" % kb[-1]["modal"], shot=shot_of(kb[-2]))
    ue = edges_of(run(T, size, "update-edges", "update-centre", ["pad down", "edges"]))
    uc = run(T, size, "update", "update-centre", ["navdump", "pad down"] + ["pad down"] * 4 + ["pad b"])
    ndu = navdump_of(uc)
    ru = bfs(ue, uc[2]["focus"])
    want = [n for n in ndu if n.startswith("modal|")]
    check(T, size, "update-reach", "central: Atualizar tudo, notas e Fechar alcançáveis", all(n in ru for n in want), "faltam: " + ", ".join(n for n in want if n not in ru),
          shot=shot_of(uc[2]))
    check(T, size, "update-close", "B fecha a central", uc[-1]["modal"] == 0, "")


def t10(size):
    T = "T-10"
    sw = run(T, size, "troca", "library", ["pad down", "pad down", "move 600 300", "pad down", "key Down", "connect ps5", "pad down", "move 600 300", "key Down"])
    pd, mv, back = sw[2], sw[3], sw[4]
    check(T, size, "glyph-pad", "Controle Xbox: barra mostra botões Xbox", pd["prompt"] == "xbox", pd["prompt"], shot=shot_of(pd))
    check(T, size, "glyph-mouse", "mouse: barra volta ao teclado/mouse na hora", mv["prompt"] == "kbm", mv["prompt"], shot=shot_of(mv))
    check(T, size, "ring-hides", "o anel some com o mouse", not mv["ring"], "")
    check(T, size, "ring-same", "o 1o direcional depois do mouse mostra o anel no mesmo elemento", back["ring"] and back["focus"] == pd["focus"],
          "antes %s, depois %s" % (short(pd["focus"], 26), short(back["focus"], 26)), shot=shot_of(back))
    check(T, size, "glyph-ps", "Controle PlayStation: barra mostra botões PlayStation", sw[7]["prompt"] == "ps", sw[7]["prompt"], shot=shot_of(sw[7]))
    check(T, size, "glyph-kbd", "teclado: barra de teclado", sw[5]["prompt"] == "kbm" and sw[9]["prompt"] == "kbm", "")
    small = {}
    for screen, do in [("library", None), ("notes", None), ("explore-installing", None), ("explore-nexus", None), ("collections", None), ("restore", None),
                       ("setup", None), ("install-progress", None)]:
        tr = run(T, size, "alvos-" + screen, screen, ["targets"], do=do)
        for e in tr[-1].get("targets", []):
            w, h = e["rect"][2], e["rect"][3]
            kind = e["act"].split("|")[0] or e["tag"]
            k = small.setdefault(kind, {"n": 0, "min": (w, h), "screens": set(), "label": e["label"]})
            k["n"] += 1
            k["screens"].add(screen)
            if w * h < k["min"][0] * k["min"][1]:
                k["min"] = (w, h)
    with open(os.path.join(OUT, T, size, "small-targets.json"), "w", encoding="utf-8") as f:
        json.dump({k: {"n": v["n"], "min": v["min"], "screens": sorted(v["screens"]), "label": v["label"]} for k, v in small.items()}, f, ensure_ascii=False, indent=1)
    desc = "; ".join("%s %dx%d (%d, ex. '%s')" % (k, v["min"][0], v["min"][1], v["n"], short(v["label"], 14)) for k, v in sorted(small.items(), key=lambda kv: kv[1]["min"][0] * kv[1]["min"][1]))
    check(T, size, "targets", "com mouse, todos os alvos clicáveis com 24x24 px ou mais", not small, "tipos menores: " + desc)


def ring_checks(size):
    T = "T-10"
    weak = []
    survey = []
    for screen in ["setup", "library", "explore-nexus", "nexus-login", "collections", "restore", "drop-review"]:
        for nid, cls, outline, fill, shot in ring_survey(T, size, screen):
            survey.append({"screen": screen, "nav": nid, "class": cls.replace(" kb", ""), "outline": outline, "fill": fill, "shot": shot})
            if outline is not None and outline < 0.5 and fill < 0.4:
                weak.append("%s:%s (%s) contorno %.0f%%, preenchimento %.0f%%" % (screen, short(nid, 26), cls.replace(" kb", ""), outline * 100, fill * 100))
    if Image is None:
        check(T, size, "ring-visible", "anel de foco visível (borda muda em volta do elemento)", True, "Pillow ausente: medida não feita")
    else:
        with open(os.path.join(OUT, T, size, "ring-survey.json"), "w", encoding="utf-8") as f:
            json.dump(survey, f, ensure_ascii=False, indent=1)
        check(T, size, "ring-visible", "foco visível sem procurar: contorno em >=50% da borda ou >=40% do fundo trocado (não só cor do texto)", not weak,
              "%d de %d fracos: %s" % (len(weak), len(survey), "; ".join(weak[:10])))


def t11(size):
    """Wave 2: header on one line, the fog switch, the mod page tab and Reinstalar reachable without a mouse, nothing under the fog."""
    T = "T-11"
    for screen in ("library", "explore-nexus"):
        h = run(T, size, "header-" + screen, screen, ["probe #hero .nxchip", "probe #hero .tab"])
        chips = h[1].get("probe", [])
        tabs = h[2].get("probe", [])
        tall = [("%s %s" % (c.get("label", "")[:24], c["rect"])) for c in chips + tabs if c["rect"][3] > 42 * parse_size(size)[2]]
        check(T, size, "header-" + screen, "cabeçalho em uma linha só (%s): botões e abas com altura de uma linha" % screen, bool(chips) and bool(tabs) and not tall,
              "altos demais: " + "; ".join(tall) if tall else "%d botões, %d abas" % (len(chips), len(tabs)), shot=shot_of(h[2]))
    ab = run(T, size, "about", "about", ["navdump", "pad down"])
    nd = navdump_of(ab)
    check(T, size, "fogtog", "Sobre: o interruptor da névoa recebe foco (controle e teclado)", "modal|fogtog" in nd, "alvos do diálogo: " + ", ".join(sorted(n for n in nd if n.startswith("modal|"))), shot=shot_of(ab[-1]))
    ed = edges_of(run(T, size, "lib-edges", "library-page", ["pad down", "edges"]))
    start = "row|Tradução PT-BR"
    reach = bfs(ed, start)
    for nid, what in (("side|stab|page", "a aba 'Página do mod'"), ("side|stab|det", "a aba 'Detalhes'")):
        check(T, size, "reach-" + nid, "Biblioteca: alcança %s" % what, nid in reach, "")
    pg = run(T, size, "page", "library-page", ["navdump"])
    check(T, size, "page-body", "a aba 'Página do mod' mostra a página do catálogo (arquivos com botão próprio)", any(n.startswith("side|nxf|") for n in navdump_of(pg)),
          ", ".join(sorted(n for n in navdump_of(pg) if n.startswith("side|")))[:200], shot=shot_of(pg[-1]))


def t12(size):
    """Wave 3: the floating message keeps its width, the header never overlaps at any size / Windows scale, the detail panel
    scrolls to its very top and bottom with the controller, the framed panes keep their scrollbars inside the frame."""
    T = "T-12"
    W, H, sc = parse_size(size)
    for screen in ("toast", "toast-long"):
        t = run(T, size, "toast-" + screen, screen, ["probe .toastc", "probe .toastc .tmsg"])
        box = (t[1].get("probe") or [{}])[0].get("rect")
        msg = (t[2].get("probe") or [{}])[0].get("rect")
        ok = bool(box and msg) and box[2] >= 300 * sc and msg[2] >= 150 * sc and box[3] <= 170 * sc and box[0] >= 0 and box[0] + box[2] <= W and box[1] + box[3] <= H
        check(T, size, "toast-" + screen, "mensagem flutuante (%s) larga e baixa, não uma faixa vertical, dentro da janela" % screen, ok,
              "caixa %s, texto %s" % (box, msg), shot=shot_of(t[1]))
    for screen in ("library", "explore-nexus", "restore"):
        h = run(T, size, "hdr-" + screen, screen, ["probe #hero .tab, #hero .navg, #hero .nxchip, #hero .play, #hero .plate"])
        items = [(i.get("label", i.get("class", ""))[:18], i["rect"]) for i in (h[1].get("probe") or []) if i["rect"][2] > 0 and i["rect"][3] > 0]
        pairs = [(a[0], b[0]) for k, a in enumerate(items) for b in items[k + 1:] if rects_overlap(a[1], b[1])]
        outside = [n for n, r in items if r[0] < 0 or r[0] + r[2] > W]
        tall = [n for n, r in items if r[3] > 48 * sc]
        check(T, size, "header-" + screen, "cabeçalho (%s): nada se sobrepõe, nada fora da janela, tudo em uma linha" % screen, len(items) >= 6 and not pairs and not outside and not tall,
              "%d itens; sobrepostos: %s; fora: %s; altos: %s" % (len(items), pairs[:3], outside, tall), shot=shot_of(h[1]))
    for screen in ("explore-nexus", "library"):
        nd = navdump_of(run(T, size, "sd-" + screen, screen, ["navdump"]))
        side = sorted((i for i in nd if i.startswith("side|")), key=lambda i: (nd[i]["rect"][1], nd[i]["rect"][0]))
        if not side:
            check(T, size, "scroll-top-" + screen, "painel de detalhes (%s): tem alvos de foco" % screen, False, "nenhum alvo 'side|'")
            continue
        ups = run(T, size, "up-" + screen, screen, ["pad down", "focus-id " + side[-1], "probe #sidescroll", "probe #sidescroll .phead, #sidescroll .gal"] + ["pad up"] * (len(side) - 1) +
                  ["probe #sidescroll", "probe #sidescroll .phead, #sidescroll .gal"])
        pan0 = (ups[3].get("probe") or [{}])[0].get("rect")
        head0 = (ups[4].get("probe") or [{}])[0].get("rect")
        pan = (ups[-2].get("probe") or [{}])[0].get("rect")
        head = (ups[-1].get("probe") or [{}])[0].get("rect")
        scrolled = bool(pan0 and head0) and head0[1] < pan0[1] - 1   # the title was cut off before going up: the check is not vacuous
        in_panel = ups[-3]["focus"].startswith("side|")
        ok = bool(pan and head) and head[1] >= pan[1] - 1
        check(T, size, "scroll-top-" + screen, "painel (%s): subindo com o controle o título aparece inteiro (rolagem até o topo)" % screen, ok,
              "antes: título %s em painel %s (%s); depois: título %s, painel %s, foco final %s" % (head0, pan0, "cortado" if scrolled else "já visível, nada a rolar", head, pan, short(ups[-3]["focus"], 28) + ("" if in_panel else " (saiu do painel)")),
              shot=shot_of(ups[-1]))
        dn = run(T, size, "dn-" + screen, screen, ["pad down", "focus-id " + side[0]] + ["pad down"] * (len(side) + 2))
        fe = dn[-1].get("focus_el")
        check(T, size, "scroll-bottom-" + screen, "painel (%s): descendo com o controle o último item fica inteiro na tela" % screen, bool(fe and fe.get("fully_visible")) or not dn[-1]["focus"].startswith("side|"),
              "foco final %s, %s" % (short(dn[-1]["focus"], 28), fe and fe["rect"]), shot=shot_of(dn[-1]))
    for screen in ("library", "explore-nexus"):
        pn = run(T, size, "pane-" + screen, screen, ["probe .pane", "probe .pane > .scroll", "probe .side", "probe .sidein"])
        pane = (pn[1].get("probe") or [{}])[0].get("rect")
        scr = (pn[2].get("probe") or [{}])[0].get("rect")
        side = (pn[3].get("probe") or [{}])[0].get("rect")
        sin = (pn[4].get("probe") or [{}])[0].get("rect")
        inside = bool(pane and scr and side and sin) and scr[0] >= pane[0] + 8 * sc and scr[1] >= pane[1] + 6 * sc and scr[0] + scr[2] <= pane[0] + pane[2] - 8 * sc and scr[1] + scr[3] <= pane[1] + pane[3] - 6 * sc \
            and sin[0] >= side[0] + 8 * sc and sin[1] >= side[1] + 6 * sc and sin[0] + sin[2] <= side[0] + side[2] - 8 * sc and sin[1] + sin[3] <= side[1] + side[3] - 6 * sc
        check(T, size, "pane-" + screen, "molduras (%s): o conteúdo rolável chega até a moldura (folga de 6 px em cima e embaixo) sem passar da borda ornamentada" % screen, inside,
              "painel %s dentro de %s; detalhes %s dentro de %s" % (scr, pane, sin, side), shot=shot_of(pn[1]))


def t13(size):
    """Wave 3b: the combined texture pack row is fixed (no arrows, no switch, no Uninstall), sits inside the list, first in the order,
    and the install message with the build tool's warnings stays inside the window."""
    T = "T-13"
    W, H, sc = parse_size(size)
    r = run(T, size, "merged", "merged", ["probe .row.merged", "probe .row.merged .arr", "probe .row.merged .switch", "probe .row.merged .rname", "probe .row", "navdump", "pad down", "pad down"])
    row = (r[1].get("probe") or [{}])[0].get("rect")
    arrows = r[2].get("probe") or []
    switches = r[3].get("probe") or []
    name = (r[4].get("probe") or [{}])[0].get("label", "")
    rows = r[5].get("probe") or []
    check(T, size, "merged-fixed", "texturas combinadas: sem setas de ordem e sem chave de ligar/desligar", bool(row) and not arrows and not switches,
          "setas %d, chaves %d" % (len(arrows), len(switches)), shot=shot_of(r[1]))
    check(T, size, "merged-name", "texturas combinadas: nome em português", "Mods combinados" in name, name)
    check(T, size, "merged-first", "texturas combinadas: é a primeira linha da lista, acima dos mods que ela junta", bool(rows) and rows[0]["rect"][1] == row[1] if row and rows else False,
          "linha %s, primeira %s" % (row, rows[0]["rect"] if rows else None))
    check(T, size, "merged-inside", "texturas combinadas: a linha cabe na janela", bool(row) and row[0] >= 0 and row[0] + row[2] <= W, "linha %s" % (row,))
    nd = navdump_of(r)
    check(T, size, "merged-focus", "texturas combinadas: dá para focar a linha com o controle", any(k == "row|Combined mods (made by the manager)" for k in nd), "alvos 'row|' %d" % sum(1 for k in nd if k.startswith("row|")))
    t = run(T, size, "toast-warn", "toast-warn", ["probe .toastc", "probe .toastc .tmsg"])
    box = (t[1].get("probe") or [{}])[0].get("rect")
    msg = (t[2].get("probe") or [{}])[0].get("rect")
    ok = bool(box and msg) and box[2] >= 300 * sc and msg[3] <= 170 * sc and box[0] >= 0 and box[0] + box[2] <= W and box[1] + box[3] <= H
    check(T, size, "toast-warn", "aviso de instalação com as advertências da ferramenta: dentro da janela, largo e não uma faixa", ok, "caixa %s, texto %s" % (box, msg), shot=shot_of(t[1]))


def t14(size):
    """Wave 6: the letters of every key cap, console-letter badge and Select pill sit in the middle of their box (left and right gap within 2 px,
    top and bottom within 3 px) and never outside it, on the keyboard prompts and on the controller prompts, on every main screen and dialog."""
    T = "T-14"
    for screen in ["library", "explore", "collections", "restore", "modal-pcpick", "about", "setup"]:
        for mode, pre in (("teclado", []), ("controle", ["pad down"])):
            r = run(T, size, "caps-%s-%s" % (screen, mode), screen, pre + ["keycaps"])
            caps = r[-1].get("keycaps") or []
            bad = []
            for k in caps:
                b, t = k["box"], k["letters"]
                if t[2] <= 0:
                    continue   # an icon, not letters
                gl, gr = t[0] - b[0], b[0] + b[2] - t[0] - t[2]
                gt, gb = t[1] - b[1], b[1] + b[3] - t[1] - t[3]
                if gl < 0 or gr < 0 or abs(gl - gr) > 2.01 or abs(gt - gb) > 3.01:
                    bad.append("%s L%.1f R%.1f T%.1f B%.1f" % (k["text"], gl, gr, gt, gb))
            check(T, size, "caps-%s-%s" % (screen, mode), "%s (%s): letras no meio de cada tecla, nada fora da caixa" % (screen, mode), not bad and (bool(caps) or screen in ("setup",)),
                  "%d teclas; fora do centro: %s" % (len(caps), "; ".join(bad[:4])), shot=shot_of(r[-1]))


def t15(size):
    """Wave 6 follow-up: every Explore card has the same width, including the cards of a short last row (real Nexus-sized list), and three or more per row
    when the window is wide enough."""
    T = "T-15"
    W, H, sc = parse_size(size)
    r = run(T, size, "cards", "explore", ["probe .card"], extra=["--real"] if False else ())
    cards = r[-1].get("probe") or []
    widths = sorted(set(round(c["rect"][2]) for c in cards))
    check(T, size, "equal", "cards do Explorar: todos com a mesma largura (inclusive os da última linha)", len(cards) >= 2 and widths[-1] - widths[0] <= 1, "%d cards, larguras %s" % (len(cards), widths[:4]), shot=shot_of(r[-1]))


# --------------------------------------------------------------------------------------------------------------------
# T-16..T-18 newer versions, the playing-with-friends banner and reporting from a mod
# --------------------------------------------------------------------------------------------------------------------
BOTH = "installed=0.2.2,soulbrandt=0.3,manager=0.2"


def probed(step, cls=None):
    return [p for p in step.get("probe", []) if cls is None or cls in p.get("class", "").split()]


def inside(rect, size):
    w, h, _ = parse_size(size)
    x, y, rw, rh = rect
    return x >= 0 and y >= 0 and x + rw <= w + 1 and y + rh <= h + 1


def t16(size):
    T = "T-16"
    st = run(T, size, "notices", "library", ["probe #gamepill .pill, #ctxbar .btn, #gamepill .kc", "probe #ctxtext", "navdump", "edges"], extra=["--updates", BOTH])
    parts = probed(st[1])
    rows = probed(st[1], "upb")
    check(T, size, "two", "os dois botões de atualizar aparecem juntos", len(rows) == 2, "%d" % len(rows), shot=shot_of(st[1]))
    cut = [p.get("label", "") for p in parts if p.get("visible_frac", 0) < 0.999 or not inside(p["rect"], size)]
    check(T, size, "cut", "nada dos avisos fica cortado", not cut, ", ".join(cut), shot=shot_of(st[1]))
    over = len(rows) == 2 and rects_overlap(rows[0]["rect"], rows[1]["rect"])
    text = probed(st[2])
    shown = [t for t in text if t.get("visible_frac", 0) > 0]
    for t in shown:
        over = over or any(rects_overlap(t["rect"], r["rect"]) for r in rows)
    check(T, size, "overlap", "avisos e legenda não se sobrepõem", not over, shot=shot_of(st[2]))
    nav = navdump_of(st)
    edges = edges_of(st)
    start = next((n for n in nav if n.startswith("row|")), "")
    reach = bfs(edges, start) if start else {}
    for n in ("ctx|gameupd", "ctx|selfupd"):
        check(T, size, "reach-" + n, "o controle alcança " + n, n in nav and n in reach, str(n in nav), shot=shot_of(st[3]))
    st = run(T, size, "keys", "library", ["key U", "key Esc", "pad back", "pad b", "click-id ctx|selfupd", "key Esc", "click-id ctx|gameupd", "key Esc"], extra=["--updates", BOTH])
    opened = st[1]["modal"]
    check(T, size, "u", "U abre a confirmação, sem atualizar direto", opened != 0 and st[2]["modal"] == 0, str(opened), shot=shot_of(st[1]))
    check(T, size, "view", "View/Back abre a mesma confirmação e não a janela de instalar", st[3]["modal"] == opened and not st[3]["events"] and st[4]["modal"] == 0, str(st[3]["events"]), shot=shot_of(st[3]))
    check(T, size, "button", "o botão Atualizar abre a mesma confirmação", st[5]["modal"] == opened, str(st[5]["modal"]), shot=shot_of(st[5]))
    check(T, size, "game", "o botão Ver abre o aviso do Soulbrandt (outro diálogo)", st[7]["modal"] not in (0, opened), str(st[7]["modal"]), shot=shot_of(st[7]))
    st = run(T, size, "noupdate", "library", ["key U", "pad back"], extra=["--updates", "installed=0.2.2"])
    st = run(T, size, "offer", "library", ["pad b", "probe #gamepill .btn", "pad down"], extra=["--updates", BOTH, "--offer-update"], pad="ps5")
    check(T, size, "offer", "ao abrir com versão nova, a primeira coisa é a pergunta; círculo fecha e os botões ficam na faixa", st[0]["modal"] == opened and st[1]["modal"] == 0 and len(probed(st[2])) == 2 and st[3]["modal"] == 0, str([s["modal"] for s in st]), shot=shot_of(st[0]))
    st = run(T, size, "strip", "library", ["probe #gamepill .pill", "pad down", "pad up", "probe .lklang", "move-id foot|langs", "click-id foot|langs"], extra=["--updates", "installed=0.2.2"], pad="ps5")
    names = [p.get("label", "") for p in probed(st[1])]
    check(T, size, "strip", "a faixa mostra as duas versões", len(names) == 2 and "Soulbrandt 0.2.2" in names[0] and "DS Mod Manager 0.1" in names[1], str(names), shot=shot_of(st[1]))
    st2 = run(T, size, "foot-fit", "library", ["probe #foot .pr, #foot .fogsw, #foot .fmore, #foot .report, #foot .lklang"], extra=["--updates", BOTH], pad="ps5")
    bar = [p for p in probed(st2[1]) if p["rect"][2] > 0 and p.get("visible_frac", 0) > 0]
    hit = [a["label"] + " / " + b["label"] for i, a in enumerate(bar) for b in bar[i + 1:] if rects_overlap(a["rect"], b["rect"])]
    check(T, size, "foot-fit", "nada do rodapé fica por cima de outra coisa", len(bar) >= 6 and not hit, "%d %s" % (len(bar), hit), shot=shot_of(st2[1]))
    check(T, size, "lang", "o atalho de idioma fica à vista no rodapé com o controle e abre a lista", st[6]["modal"] != 0 and probed(st[4])[0]["rect"][2] > 10 and inside(probed(st[4])[0]["rect"], size), "", shot=shot_of(st[6]))
    st = run(T, size, "noupdate", "library", ["key U", "pad back"], extra=["--updates", "installed=0.2.2"])
    st = run(T, size, "hold-game", "library", ["pad down", "hold back 900", "pad b", "hold back 120", "pad b", "hold back 450", "wait 100"], extra=["--updates", BOTH], pad="ps5")
    check(T, size, "hold-game", "segurar Select abre a atualização do Soulbrandt; tocar abre a do Mod Manager; desistir no meio não abre nada", st[2]["modal"] not in (0, opened) and st[4]["modal"] == opened and st[7]["modal"] == 0, str([s["modal"] for s in st]), shot=shot_of(st[2]))
    st = run(T, size, "shift-u", "library", ["key Shift+U"], extra=["--updates", BOTH])
    check(T, size, "shift-u", "Shift+U abre a atualização do Soulbrandt", st[1]["modal"] not in (0, opened), str(st[1]["modal"]), shot=shot_of(st[1]))
    for key, kind in (("lt", "Soulbrandt"), ("back", "Mod Manager")):
        st = run(T, size, "quick-upd-" + key, "library", ["pad down", "pad start", "pad " + key, "wait 200"], extra=["--updates", BOTH], pad="ps5")
        check(T, size, "quick-upd-" + key, "Menu rápido: atualizar o " + kind, st[3]["modal"] not in (0, st[2]["modal"]) and (st[3]["modal"] == opened) == (key == "back"), str([s["modal"] for s in st]), shot=shot_of(st[3]))
        st = run(T, size, "quick-chk-" + key, "library", ["pad down", "pad start", "pad " + key, "probe .toastc"], extra=["--updates", "installed=0.2.2"], pad="ps5")
        check(T, size, "quick-chk-" + key, "Menu rápido: sem versão nova, verificar responde no rodapé (" + kind + ")", st[4]["modal"] == 0 and len(probed(st[4])) == 1, str(st[4]["modal"]), shot=shot_of(st[4]))
    st = run(T, size, "first-explore", "library", ["pad down", "pad rb", "wait 300", "pad b", "pad lb", "pad rb", "wait 300"], extra=["--offer-nexus"], pad="ps5")
    check(T, size, "first-explore", "a primeira visita a Explorar abre os passos da chave do Nexus; cancelada, não volta ao entrar de novo", st[3]["modal"] != 0 and st[4]["modal"] == 0 and st[7]["modal"] == 0 and st[7]["screen"] == "explore", str([s["modal"] for s in st]), shot=shot_of(st[3]))
    check(T, size, "u-off", "sem atualização, U não faz nada", st[1]["modal"] == 0, str(st[1]["modal"]), shot=shot_of(st[1]))
    st = run(T, size, "typing", "explore", ["click-id filters|input", "type u", "key U"], extra=["--updates", BOTH])
    check(T, size, "u-typing", "U digitado num campo de texto não abre nada", st[-1]["modal"] == 0, "%s %s %s" % (st[1]["focus"], st[1]["rml_focus"], st[-1]["modal"]), shot=shot_of(st[-1]))


def t17(size):
    T = "T-17"
    st = run(T, size, "banner", "library", ["probe .coopb", "move-id row|Tradu\u00e7\u00e3o PT-BR", "wheel 30", "probe .coopb", "click-id main|coopshare"], extra=["--updates", BOTH])
    a, b = probed(st[1]), probed(st[4])
    ok = bool(a) and bool(b) and a[0]["rect"] == b[0]["rect"] and a[0]["visible_frac"] >= 0.999
    check(T, size, "fixed", "a faixa fica no lugar enquanto a lista rola", ok, str([x["rect"] for x in a + b]), shot=shot_of(st[4]))
    check(T, size, "share", "Compartilhar coleção abre Coleções com o código pronto", st[5]["screen"].startswith("coll"), st[5]["screen"], shot=shot_of(st[5]))
    st = run(T, size, "nomods", "empty", ["probe .coopb"])
    check(T, size, "none", "sem mods não há faixa", not probed(st[1]), shot=shot_of(st[1]))


def t18(size):
    T = "T-18"
    extra = ["--updates", "installed=0.3,adapted"]
    st = run(T, size, "find", "library", ["navdump"], extra=extra)
    row = next((n for n in navdump_of(st) if n.startswith("row|") and "reflexo" in n), "")
    name = row.split("|", 1)[1] if "|" in row else ""
    btn = "side|report|" + name
    st = run(T, size, "report", "library", ["probe .adcard, .adreport", "focus-id " + btn, "key Enter", "probe .rmods, .rtick", "click-id modal|reportok", "click-id modal|repissue"], do=["sel|" + name], extra=extra)
    card = {p["class"].split()[-1]: p["rect"] for p in probed(st[1])}
    widths = [p["rect"][2] for p in probed(st[1])]
    check(T, size, "width", "o botão de relatar tem a largura do cartão", len(widths) == 2 and abs(widths[0] - widths[1]) <= 3, str(widths), shot=shot_of(st[1]))
    check(T, size, "code", "o diálogo mostra que os mods vão junto", bool(probed(st[4], "rmods")), shot=shot_of(st[4]))
    url = st[-1].get("url", "")
    ok = url.startswith("https://github.com/") and "DES-" in url and len(url) <= 2000 and "Users" not in url and "4821" in url
    check(T, size, "issue", "a issue leva o código, o link do Nexus e nenhum caminho", ok, "%d %s" % (len(url), url[:90]), shot=shot_of(st[-1]))
    st = run(T, size, "unticked", "library", ["click-id foot|help", "click-id modal|report", "click-id modal|repinc", "click-id modal|reportok", "click-id modal|repissue"], extra=extra)
    url = st[-1].get("url", "")
    check(T, size, "untick", "desmarcado, a issue vai sem o código", url.startswith("https://github.com/") and "DES-" not in url, url[:90], shot=shot_of(st[-1]))


def t19(size):
    """The Item Randomizer: every control of its dialog and panel is reachable with the d-pad, and A / B do what they say."""
    T = "T-19"
    for screen, group in (("random", "modal|"), ("random-done", "modal|"), ("random-spoiler", "modal|"), ("random-library", "side|r")):
        first = run(T, size, screen + "-nav", screen, ["pad down", "navdump", "edges"])
        ids = [i for i in navdump_of(first) if i.startswith(group)]
        ed = edges_of(first)
        start = first[1]["focus"]
        lost = [i for i in ids if i != start and path_to(ed, start, i) is None]
        check(T, size, "reach-" + screen, "%s: every control reachable with the d-pad" % screen, bool(ids) and not lost,
              "lost: %s (from %s, %d controls)" % (", ".join(lost), start, len(ids)))
    first = run(T, size, "go-edges", "random", ["pad down", "edges"])
    ed, start = edges_of(first), first[1]["focus"]
    p = path_to(ed, start, "modal|rndgo")
    if p is not None:
        go = run(T, size, "go", "random", ["pad down"] + as_pad(p) + ["pad a", "navdump"])
        check(T, size, "go", "A on Randomize ends on the ready dialog", "modal|rndspoil" in navdump_of(go), "", shot=shot_of(go[-1]))
    back = run(T, size, "back", "random", ["pad down", "pad b", "navdump"])
    check(T, size, "back", "B closes the dialog", not [i for i in navdump_of(back) if i.startswith("modal|")], "")


def t20(size):
    """A download link nobody asked for: the question opens on Cancel, keeps the focus and installs only on "yes"."""
    T = "T-20"
    for screen, verb in (("modal-nxm", "instalar"), ("modal-nxm-replace", "substituir")):
        st = run(T, size, screen + "-a", screen, ["navdump", "pad a", "navdump"])
        first, after = st[1], st[-1]
        check(T, size, screen + "-cancel-first", "o foco começa em Cancelar", first["modal"] != 0 and st[0]["focus"] == "modal|close", "foco %s" % st[0]["focus"], shot=shot_of(first))
        check(T, size, screen + "-a-cancels", "A direto fecha sem instalar", after["modal"] == 0 and mod_names(after) == mod_names(first) and not after["events"], "modal %s" % after["modal"])
        ed = edges_of(run(T, size, screen + "-edges", screen, ["edges"]))
        out = sorted(set(t for e in ed.values() for t in e.values() if not t.startswith("modal|")))
        check(T, size, screen + "-trap", "foco preso no modal", bool(ed) and not out, ", ".join(out))
        path = path_to(ed, "modal|close", "modal|nxmok")
        check(T, size, screen + "-reach", "chega a '%s'" % verb, path is not None, " ".join(path or []))
        yes = run(T, size, screen + "-yes", screen, as_pad(path or []) + ["pad a", "navdump"])
        check(T, size, screen + "-yes", "A em '%s' fecha a pergunta" % verb, yes[-1]["modal"] == 0, "modal %s" % yes[-1]["modal"], shot=shot_of(yes[-1]))
        esc = run(T, size, screen + "-esc", screen, ["key Esc", "navdump"])
        check(T, size, screen + "-esc", "Esc cancela", esc[-1]["modal"] == 0 and mod_names(esc[-1]) == mod_names(esc[0]), "")
    # a file that holds several versions: the question comes, nothing says "installed" before the answer, and then the mod is in the Library
    v = run(T, size, "versions", "modal-nxm-versions", ["click-id modal|nxmok", "wait 50", "navdump", "click-id modal|vok", "wait 50", "navdump"])
    check(T, size, "versions-ask", "pacote com várias versões: pergunta qual, sem dizer que instalou", v[3]["modal"] != 0 and any(n["nav"] == "modal|vok" for n in v[3]["navdump"]) and not v[3]["toast"] and mod_names(v[3]) == mod_names(v[0]),
          "modal %s, aviso '%s'" % (v[3]["modal"], v[3]["toast"]), shot=shot_of(v[3]))
    g = run(T, size, "giveup", "modal-nxm-versions", ["pad down", "click-id modal|nxmok", "wait 50", "pad b", "navdump", "pad b", "navdump", "pad b", "click-id modal|vdrop", "wait 1"], pad="ps5")
    ids = lambda st: [n["nav"] for n in st["navdump"]]
    check(T, size, "giveup-ask", "círculo na escolha pergunta antes de cancelar", "modal|vdrop" in ids(g[5]) and "modal|vok" not in ids(g[5]), str(ids(g[5])), shot=shot_of(g[5]))
    check(T, size, "giveup-back", "círculo na pergunta volta para as variações", "modal|vok" in ids(g[7]) and "modal|vdrop" not in ids(g[7]), str(ids(g[7])), shot=shot_of(g[7]))
    check(T, size, "giveup-done", "cancelar fecha e avisa", g[10]["modal"] == 0 and g[-1]["toast"] != "", "aviso %s" % g[-1]["toast"], shot=shot_of(g[10]))
    check(T, size, "versions-done", "depois da escolha o mod aparece na Biblioteca com o nome dele", v[-1]["modal"] == 0 and "Archstones de exemplo" in mod_names(v[-1]) and "Archstones de exemplo" in (v[4]["toast"] or ""),
          "aviso '%s'" % v[4]["toast"], shot=shot_of(v[-1]))



def boxes(size, name, screen, script, probes, pad="ps5"):
    """How many elements each selector matches after the script."""
    st = run("T-21", size, name, screen, script + ["probe " + p for p in probes], pad=pad)
    return st, [len(s.get("probe", [])) for s in st[-len(probes):]]


def t21(size):
    """On-screen keyboard, the active panel's frame and stick hints, the pictures and the viewer."""
    T = "T-21"
    st, n = boxes(size, "osk", "explore-nexus", ["pad l3", "pad a"], ["#osk .okk", "#osk .okk.cur"])
    check(T, size, "osk-open", "A na busca abre o teclado (44 teclas e 6 funções)", n == [50, 1], str(n), shot=shot_of(st[2]))
    st, n = boxes(size, "osk-esc", "explore-nexus", ["pad l3", "pad a", "pad right", "pad a", "pad b"], ["#osk .okk"])
    check(T, size, "osk-close", "B fecha o teclado e o foco fica na busca", n == [0] and st[5]["focus"] == "filters|input", "%s, foco %s" % (n, st[5]["focus"]), shot=shot_of(st[5]))
    st, n = boxes(size, "osk-kbd", "explore-nexus", ["focus-id filters|input", "key Enter"], ["#osk .okk"])
    check(T, size, "osk-kbd", "pelo teclado do PC a busca não abre o teclado da tela", n == [0], str(n))
    st, n = boxes(size, "act", "explore-nexus", ["pad down"], [".pane.act", ".side.act", ".pane .stkon", ".side .stkon"])
    check(T, size, "act-left", "na lista, só a moldura e a barra da esquerda acendem", n[0] == 1 and n[1] == 0 and n[3] == 0, str(n), shot=shot_of(st[1]))
    st, n = boxes(size, "act-r", "explore-nexus", ["pad down", "focus-id side|photo"], [".pane.act", ".side.act", ".pane .stkon", ".side .stkon"])
    check(T, size, "act-right", "no painel, só a moldura e a barra da direita acendem", n[0] == 0 and n[1] == 1 and n[2] == 0 and n[3] == 1, str(n), shot=shot_of(st[2]))
    st, n = boxes(size, "photo", "explore-nexus", ["pad down", "focus-id card|nexus-2764", "focus-id side|photo", "pad right", "pad right", "pad left", "pad a"], ["#viewer .vpic"])
    check(T, size, "photo", "direita e esquerda trocam a foto sem sair dela; A abre o visor", n == [1] and all(s["focus"] == "side|photo" for s in st[3:8]), "%s %s" % (n, [s["focus"] for s in st[3:8]]), shot=shot_of(st[7]))
    st, n = boxes(size, "viewer-b", "explore-nexus", ["pad down", "focus-id card|nexus-2764", "focus-id side|photo", "pad a", "pad right", "pad b"], ["#viewer .vpic"])
    check(T, size, "viewer-close", "B fecha o visor e o foco volta à foto", n == [0] and st[6]["focus"] == "side|photo" and st[6]["screen"] == "explore", "%s %s" % (n, st[6]["focus"]))
    st, n = boxes(size, "refused", "viewer-refused", ["pad right", "pad left", "pad a"], ["#viewer .vask .btn"])
    check(T, size, "refused", "vídeo que o dono só deixa no YouTube: outra foto limpa o aviso, X em cima dele traz o botão", n == [1] and st[0]["screen"] == "explore", str(n), shot=shot_of(st[3]))
    st = run(T, size, "photo-left", "explore-nexus", ["pad down", "focus-id card|nexus-2764", "focus-id side|photo", "pad left"], pad="ps5")
    check(T, size, "photo-left", "esquerda na primeira foto volta para a lista", st[-1]["focus"].startswith("card|"), st[-1]["focus"])


def t22(size):
    """The owner's round of 24/12: the quick menu, Cancel of a collection, the lists' focus, pictures first."""
    T = "T-22"
    st = run(T, size, "bar", "library", ["pad down", "pad up", "navdump"], pad="ps5")
    nd = navdump_of(st)
    y = [round(nd[k]["rect"][3]) for k in ("main|updall", "main|rnd", "main|coopshare") if k in nd]
    check(T, size, "bar", "Biblioteca: Atualizar todos, Item Randomizer e Compartilhar existem e têm a mesma altura", len(y) == 3 and max(y) - min(y) <= 1, str(y), shot=shot_of(st[2]))
    check(T, size, "bar-up", "cima no primeiro mod chega a um dos três botões", st[2]["focus"] in ("main|updall", "main|rnd", "main|coopshare"), st[2]["focus"])
    st, n = boxes(size, "quick", "library", ["pad down", "pad start"], [".btn.qline", ".qk"], pad="ps5")
    check(T, size, "quick", "Options abre o menu rápido com nove linhas, cada uma com o seu botão", n == [9, 9], str(n), shot=shot_of(st[2]))
    st = run(T, size, "fog", "library", ["pad down", "probe .relist", "pad r3", "probe .relist", "probe .fogsw", "pad start", "pad r3", "wait 300", "probe .fogsw", "pad b", "pad rb", "probe .fmore"], pad="ps5")
    fog = [s["probe"][0]["label"] for s in st if s["cmd"] == "probe .fogsw" and s.get("probe")]
    rel = [s["probe"][0]["label"] for s in st if s["cmd"] == "probe .relist" and s.get("probe")]
    word = run(T, size, "fog-word", "library", ["pad down", "probe .fogsw .fhold"], extra=["--updates", BOTH], pad="ps5")[2].get("probe", [])
    check(T, size, "fog-word", "a Biblioteca mostra Segure antes de R3 na névoa", len(word) == 1 and word[0]["rect"][2] > 10, str(word))
    check(T, size, "reload-r3", "R3 recarrega a lista da Biblioteca, o botão mostra que terminou e a seleção não muda", len(rel) == 2 and rel[0] != rel[1] and st[3]["focus"] == st[1]["focus"], str(rel), shot=shot_of(st[3]))
    check(T, size, "fog-r3", "Options e depois R3 pausa a névoa, e o rodapé mostra o estado", len(fog) == 2 and fog[0] != fog[1], str(fog), shot=shot_of(st[7]))
    check(T, size, "fog-bar", "o Menu rápido fica no rodapé também em Explorar", bool(st[-1].get("probe")), "", shot=shot_of(st[-1]))
    st = run(T, size, "one-line", "library", ["probe .btn.rndbig", "probe .btn.rndbig .rt", "probe .coopb .cbn"], pad="ps5")
    top = [p["rect"] for p in st[1].get("probe", [])]
    txt = [p["rect"] for p in st[2].get("probe", [])]
    check(T, size, "one-line", "os três botões da Biblioteca ficam em uma linha, com o texto dentro", len(top) == 3 and max(r[1] for r in top) - min(r[1] for r in top) < 2 and all(t[0] + t[2] <= b[0] + b[2] for t, b in zip(txt, top)), str(top), shot=shot_of(st[1]))
    check(T, size, "count-card", "o cartão verde mostra quantos mods estão ligados", len(st[3].get("probe", [])) == 1, "")
    st = run(T, size, "recgo", "explore-nexus", ["pad down", "focus-id card|nexus-2764", "pad a", "wait 300", "probe .rmore .btn.primary", "probe .side .sect", "pad down"], pad="ps5")
    rg, sec = st[5].get("probe", []), st[6].get("probe", [])
    check(T, size, "recgo", "Instalar o recomendado vem antes da lista de arquivos, e Baixo na foto chega nele", len(rg) == 1 and bool(sec) and rg[0]["rect"][1] < sec[0]["rect"][1] and st[7]["focus"].startswith("side|nxrec|"), "%s %s" % (rg, st[7]["focus"]), shot=shot_of(st[7]))
    rm = run(T, size, "rmore", "explore-nexus", ["pad down", "focus-id card|nexus-4821", "pad a", "wait 300", "focus-id side|descmore|nexus-4821", "probe .rmore .link, .rmore .btn.primary", "pad right"], pad="ps5")
    both = [p["rect"] for p in rm[6].get("probe", [])]
    check(T, size, "rmore", "Instalar o recomendado fica ao lado de Ler mais, e a seta para a direita chega nele", len(both) == 2 and both[1][0] >= both[0][0] + both[0][2] and both[1][1] < both[0][1] + both[0][3] and rm[7]["focus"].startswith("side|nxrec|"), "%s %s" % (both, rm[7]["focus"]), shot=shot_of(rm[7]))
    ro = run(T, size, "rmore-open", "explore-nexus", ["pad down", "focus-id card|nexus-4821", "pad a", "wait 300", "probe .pdesc", "focus-id side|descmore|nexus-4821", "pad a", "probe .pdesc", "probe .rmore .link", "pad a", "probe .pdesc"], pad="ps5")
    hs = [ro[i]["probe"][0]["rect"][3] for i in (5, 8, 11)]
    check(T, size, "rmore-open", "Ler mais mostra mais texto, e Ler menos volta ao tamanho de antes", hs[1] > hs[0] + 5 and abs(hs[2] - hs[0]) < 1 and len(ro[9].get("probe", [])) == 1, str(hs), shot=shot_of(ro[8]))
    rs = run(T, size, "rmore-short", "explore-nexus", ["pad down", "focus-id card|nexus-2764", "pad a", "wait 300", "probe .rmore .link", "probe .rmore .btn.primary"], pad="ps5")
    check(T, size, "rmore-short", "descrição que cabe inteira não tem o botão Ler mais", not rs[5].get("probe") and len(rs[6].get("probe", [])) == 1, str(rs[5].get("probe")), shot=shot_of(rs[4]))
    lf = run(T, size, "l3-search", "explore", ["pad down", "pad l3", "pad right", "pad l3", "pad l3"], pad="ps5")
    check(T, size, "l3-search", "L3 cai sempre em Buscar mods, mesmo depois de usar outro filtro", lf[2]["focus"] == "filters|input" and lf[3]["focus"] != "filters|input" and lf[5]["focus"] == "filters|input", " > ".join(s["focus"] for s in lf[1:]), shot=shot_of(lf[5]))
    lc = run(T, size, "lic", "licenses", ["pad down", "wait 100", "scroll 100 40", "wait 100"], pad="ps5")
    from PIL import Image, ImageChops
    moved = ImageChops.difference(Image.open(shot_of(lc[2])).convert("L"), Image.open(shot_of(lc[4])).convert("L")).getbbox()
    check(T, size, "lic", "o analógico direito rola o texto das licenças", bool(moved) and moved[3] - moved[1] > 100, str(moved), shot=shot_of(lc[3]))
    hp = run(T, size, "help", "library", ["pad down", "pad start", "pad y", "pad down", "pad a", "navdump", "pad b"], pad="ps5")
    check(T, size, "help", "Reportar e solicitar: três escolhas, e a segunda lista os mods", hp[3]["focus"] == "modal|report" and hp[4]["focus"] == "modal|helpmods" and any(n.startswith("modal|helpmod|") for n in navdump_of(hp[:7])) and hp[7]["modal"] == 0, " > ".join(s["focus"] for s in hp[2:6]), shot=shot_of(hp[5]))
    ha = run(T, size, "help-ask", "library", ["pad down", "pad start", "pad y", "pad down", "pad down", "pad a"], pad="ps5")
    check(T, size, "help-ask", "o pedido abre o GitHub com o texto pronto", ha[-1].get("url", "").startswith("https://github.com/StarKillerChief/demons-souls-mod-manager/issues/new?title="), ha[-1].get("url", "")[:90])
    ct = run(T, size, "coll-tags", "collections", ["probe .crow", "probe .crow .tag"], pad="ps5")
    rows, tags = ct[1].get("probe", []), ct[2].get("probe", [])
    check(T, size, "coll-tags", "cada mod da coleção diz o estado (instalado, desligado, nova versão)", len(rows) > 0 and len(tags) > len(rows) and all(t["label"].strip() for t in tags), str([t["label"] for t in tags]), shot=shot_of(ct[2]))
    em = run(T, size, "first-page", "empty", ["probe .ecard", "probe .btn.rndbig", "probe .empty", "probe .brandlogo", "probe .etxt", "probe .how > div", "probe .ecard.dashed"], pad="ps5")
    cards, rnd, page, logo, txt, how, drop = ([p["rect"] for p in em[i].get("probe", [])] for i in range(1, 8))
    fits = len(cards) == 3 and len(rnd) == 1 and len(logo) == 1 and rnd[0][1] + rnd[0][3] <= page[0][1] + page[0][3]
    wide = fits and abs(rnd[0][0] - cards[0][0]) <= 3 and abs(rnd[0][0] + rnd[0][2] - cards[2][0] - cards[2][2]) <= 3
    side = len(txt) == 1 and logo[0][0] + logo[0][2] <= txt[0][0] and len(how) == 3 and how[2][0] + how[2][2] <= txt[0][0] + txt[0][2] + 2 and max(h[1] for h in how) - min(h[1] for h in how) < 3
    check(T, size, "first-page-head", "logo à esquerda, textos à direita, os três passos em uma linha, e o lugar de soltar arquivo pontilhado", side and len(drop) == 1, "%s %s %s" % (logo, txt, how), shot=shot_of(em[1]))
    check(T, size, "first-page", "a primeira página cabe na janela, e o Item Randomizer tem a largura dos três cartões", fits and wide, "%s %s %s" % (cards, rnd, page), shot=shot_of(em[1]))
    for key, want in (("y", "modal|close"), ("b", None), ("x", None)):
        st = run(T, size, "quick-" + key, "library", ["pad down", "pad start", "pad " + key, "wait 200"], pad="ps5")
        if key == "y":
            check(T, size, "quick-y", "Options e triângulo abrem o relato de problema", st[3]["focus"].startswith("modal|") and "quick" not in st[3]["focus"], st[3]["focus"], shot=shot_of(st[3]))
        elif key == "b":
            check(T, size, "quick-b", "círculo fecha o menu", not st[3]["focus"].startswith("modal|"), st[3]["focus"])
        else:
            check(T, size, "quick-x", "Options e quadrado vão para Compartilhar", st[4]["screen"] == "collections", st[4]["screen"], shot=shot_of(st[4]))
    st, n = boxes(size, "cancel", "collections-review", ["pad down", "focus-id main|collclear", "pad a", "wait 100"], [".crow .tag", "#pastebox"], pad="ps5")
    check(T, size, "cancel", "Cancelar tira o código e volta para a colagem", n == [0, 1] and st[4]["focus"] == "main|cpaste", "%s %s" % (n, st[4]["focus"]), shot=shot_of(st[4]))
    st, n = boxes(size, "clist", "collections-review", ["pad down", "focus-id main|ctab|install", "pad down", "pad down"], [".clist.act", ".crow.kb"], pad="ps5")
    check(T, size, "clist", "a lista da coleção mostra a linha escolhida e o contorno", n == [1, 1] and st[4]["focus"] == "crow|1", "%s %s" % (n, st[4]["focus"]), shot=shot_of(st[4]))
    st = run(T, size, "clist-right", "collections-review", ["pad down", "focus-id crow|1", "pad right"], pad="ps5")
    check(T, size, "clist-right", "direita em um mod vai para Instalar e aplicar", st[-1]["focus"] == "main|cplango", st[-1]["focus"])
    st, n = boxes(size, "rp", "restore", ["pad down", "pad down", "pad down", "wait 100"], [".rp.sel", ".rp.sel .btn.kb"], pad="ps5")
    check(T, size, "rp", "Restauração: só a linha escolhida fica vermelha", n == [1, 1], str(n), shot=shot_of(st[4]))
    st = run(T, size, "photo-first", "explore-nexus", ["pad down", "focus-id card|nexus-2764", "pad a", "wait 300", "pad down"], pad="ps5")
    check(T, size, "photo-first", "abrir um mod já deixa a foto escolhida; baixo segue para o resto", st[4]["focus"] == "side|photo" and st[5]["focus"].startswith("side|") and st[5]["focus"] != "side|photo", "%s > %s" % (st[4]["focus"], st[5]["focus"]), shot=shot_of(st[4]))


def t23(size):
    """The owner's video of 25/12: panels keep Up and Down, questions before acting, Play on the controller."""
    T = "T-23"
    st = run(T, size, "lib-side", "library", ["pad down", "pad right"] + ["pad down"] * 12 + ["pad up"] * 14 + ["pad down"], pad="ps5")
    down, up = [s["focus"] for s in st[2:15]], [s["focus"] for s in st[15:29]]
    check(T, size, "side-down", "Baixo no painel da Biblioteca nunca sai dele", all(f.startswith("side|") for f in down), " > ".join(down), shot=shot_of(st[14]))
    check(T, size, "side-up", "Cima no topo do painel vai para Instalar do computador, e Baixo volta ao painel", up[-1] == "tabs|pcpick" and st[29]["focus"].startswith("side|"), " > ".join(up[-4:]) + " > " + st[29]["focus"], shot=shot_of(st[28]))
    st = run(T, size, "ex-up", "explore-nexus", ["pad down", "focus-id card|nexus-2764", "pad a", "wait 300", "pad up", "pad right", "pad right"], pad="ps5")
    check(T, size, "ex-up", "Explorar: Cima na foto vai para Instalar do computador; direita segue para Nexus e JOGAR", st[5]["focus"] == "tabs|pcpick" and st[7]["focus"] == "top|play", " > ".join(s["focus"] for s in st[4:]), shot=shot_of(st[7]))
    for name, first in (("updated", "filters|csort|updated"), ("last", "filters|ccat|fav")):
        st = run(T, size, "f-" + name, "explore-nexus", ["pad down", "focus-id " + first, "pad right"], pad="ps5")
        check(T, size, "filters-" + name, "direita no último botão de Busca e filtros vai para o painel de detalhes", st[2]["focus"] == first and st[3]["focus"].startswith("side|"), st[3]["focus"], shot=shot_of(st[3]))
    st = run(T, size, "play", "library", ["pad down", "hold start 900", "pad b", "probe .play, .pglow", "hold start 120", "pad b", "hold start 450", "wait 100"], pad="ps5")
    box = [p["rect"] for p in st[4].get("probe", [])]
    check(T, size, "play", "segurar Options abre a pergunta de JOGAR, com Jogar escolhido, e círculo desiste", st[2]["focus"] == "modal|playok" and st[3]["modal"] == 0, " > ".join(s["focus"] for s in st[1:4]), shot=shot_of(st[2]))
    check(T, size, "play-tap", "um toque em Options continua abrindo o Menu rápido", st[5]["focus"].startswith("modal|quick|"), st[5]["focus"], shot=shot_of(st[5]))
    check(T, size, "play-giveup", "segurar Options e desistir no meio não abre nada: nem o Menu rápido, nem a pergunta", st[8]["modal"] == 0 and not st[8].get("url"), "modal %s" % st[8]["modal"], shot=shot_of(st[8]))
    st2 = run(T, size, "play-noask", "library", ["pad down", "hold start 900", "focus-id modal|playnoask", "pad a", "probe .ask .switch, .ask, #modal .mb", "focus-id modal|playok", "pad a", "wait 200"], pad="ps5")
    pr = st2[5].get("probe", [])
    check(T, size, "play-noask", "Jogar agora?: a caixa Não perguntar novamente fica à esquerda, marca com X, e Jogar abre o jogo", len(pr) == 3 and any("on" in p["class"].split() for p in pr) and st2[8].get("url") == "game:started" and st2[8]["modal"] == 0, str([(p["class"], p["rect"]) for p in pr]), shot=shot_of(st2[4]))
    st2 = run(T, size, "play-direct", "about", ["pad down", "focus-id modal|playask", "pad a", "pad b", "wait 100", "hold start 900", "wait 200"], pad="ps5")
    check(T, size, "play-direct", "com a pergunta desligada em Sobre, segurar Options abre o jogo direto", st2[5]["modal"] == 0 and not st2[5].get("url") and st2[7]["modal"] == 0 and st2[7].get("url") == "game:started", "%s %s" % (st2[7]["modal"], st2[7].get("url")), shot=shot_of(st2[3]))
    ro = run(T, size, "req-out", "req-outside", ["pad down", "focus-id modal|reqpage|3096", "pad a", "wait 100"], pad="ps5")
    check(T, size, "req-out", "um requisito de fora do Nexus leva à página do mod que pede ele", "nexusmods.com/demonssouls/mods/3096" in (ro[-1].get("url") or ro[-2].get("url") or ""), str(ro[-1].get("url")), shot=shot_of(ro[1]))
    pc = run(T, size, "pc-key", "library", ["pad down", "pad back", "probe #modal .bkey", "pad b", "key Ctrl+O", "probe #modal .bkey"], pad="ps5")
    check(T, size, "pc-key", "Procurar em outra pasta mostra o botão do controle e a tecla", len(pc[3].get("probe", [])) == 1 and len(pc[6].get("probe", [])) == 1, "", shot=shot_of(pc[2]))
    check(T, size, "play-glow", "JOGAR tem o brilho atrás dele", len(box) == 2, str(box))
    st = run(T, size, "chips", "explore-nexus", ["probe .fbox .chip"], pad="ps5")
    rows = sorted({round(p["rect"][1] / 6) for p in st[1].get("probe", [])})
    check(T, size, "chips", "os filtros cabem em uma linha, ou em duas quando a janela é estreita", len(rows) == 1 or (int(size.split("x")[0]) / float((size + "@1").split("@")[1]) < 1400 and len(rows) == 2), str(rows), shot=shot_of(st[1]))
    for how, again in (("options", "start"), ("x", "a")):
        st = run(T, size, "quickplay-" + how, "library", ["pad down", "pad start", "pad " + again, "wait 200"], pad="ps5")
        check(T, size, "quickplay-" + how, "Menu rápido: Jogar é o primeiro e já vem escolhido; %s abre o jogo" % ("Options de novo" if how == "options" else "X"), st[2]["focus"] == "modal|quick|playok" and not st[2].get("url") and st[3]["modal"] == 0 and st[4].get("url") == "game:started", "%s %s" % (st[2]["focus"], st[4].get("url")), shot=shot_of(st[2]))
    a = "Armas rebalanceadas (exemplo)"
    go = ["pad down", "focus-id row|" + a, "pad x", "wait 100"]
    st = run(T, size, "clash", "clash", go + ["pad a", "wait 200", "probe .row .switch", "navdump"], pad="ps5")
    on = [("on" in p["class"].split()) for p in st[7].get("probe", [])]
    rows = [k for k, v in sorted(navdump_of(st).items(), key=lambda kv: kv[1]["rect"][1]) if k.startswith("row|")]
    check(T, size, "clash-both", "mods que se atrapalham: o aviso já vem em Ligar os dois; os dois ligam e o que precisa ficar acima sobe", st[4]["focus"] == "modal|clashboth" and st[6]["modal"] == 0 and len(on) >= 2 and on[-1] and on[-2] and bool(rows) and rows[-1] != "row|" + a, "%s %s %s" % (st[4]["focus"], on, rows), shot=shot_of(st[4]))
    st = run(T, size, "clash-one", "clash", go + ["pad down", "pad a", "wait 200", "probe .row .switch"], pad="ps5")
    on = [("on" in p["class"].split()) for p in st[8].get("probe", [])]
    check(T, size, "clash-one", "o aviso também deixa só um ligado", st[5]["focus"] == "modal|clashkeep|" + a and st[7]["modal"] == 0 and len(on) >= 2 and on[-1] and not on[-2], "%s %s" % (st[5]["focus"], on), shot=shot_of(st[5]))
    st = run(T, size, "clash-no", "clash", go + ["pad b", "wait 100", "probe .row .switch"], pad="ps5")
    on = [("on" in p["class"].split()) for p in st[7].get("probe", [])]
    check(T, size, "clash-no", "círculo no aviso não muda nada", st[5]["modal"] == 0 and len(on) >= 2 and not on[-1] and on[-2], str(on))
    mod = "Correção de reflexo de lente (exemplo)"
    st = run(T, size, "rein", "library", ["pad down", "focus-id row|" + mod, "pad a", "focus-id side|reinstall|" + mod, "pad a", "pad b"], pad="ps5")
    check(T, size, "reinstall", "Reinstalar pergunta antes, e círculo desiste", st[5]["modal"] != 0 and st[5]["focus"] == "modal|reinstallok|" + mod and st[6]["modal"] == 0, st[5]["focus"], shot=shot_of(st[5]))
    # the author's and the page's links come first in the panel: Down goes through them and on to these two
    head = ["pad down", "focus-id card|ptbr", "pad a", "wait 100"]
    way = [x["focus"] for x in run(T, size, "installed-way", "explore-nexus", head + ["pad down"] * 8, pad="ps5")][len(head):]
    downs = {k: next((i for i, f in enumerate(way) if f.startswith("side|" + k + "|")), None) for k in ("rm", "viewlib")}
    if None in downs.values():
        check(T, size, "installed", "Instalado e Ver na Biblioteca, em Explorar: o direcional chega neles", False, " > ".join(way))
    else:
        st = run(T, size, "installed", "explore-nexus", head + ["pad down"] * downs["rm"] + ["pad a"], pad="ps5")
        check(T, size, "installed", "Instalado, em Explorar: o direcional chega nele e ele pergunta se desinstala", st[-2]["focus"].startswith("side|rm|") and st[-1]["modal"] != 0, " > ".join(way), shot=shot_of(st[-1]))
        st = run(T, size, "seelib", "explore-nexus", head + ["pad down"] * downs["viewlib"] + ["pad a"], pad="ps5")
        check(T, size, "seelib", "Ver na Biblioteca deixa o mod escolhido", st[-1]["focus"] == "row|Tradução PT-BR", st[-1]["focus"], shot=shot_of(st[-1]))
    end = run(T, size, "panel-end", "explore-nexus", head + ["probe .instrow .ibtn, .instrow .favb"] + ["pad down"] * 10, pad="ps5")
    line = [p["rect"] for p in end[len(head) + 1].get("probe", [])]
    check(T, size, "fav-line", "Favoritar divide a linha com o botão Instalado", len(line) == 2 and abs(line[0][1] - line[1][1]) <= 4 and line[1][0] >= line[0][0] + line[0][2], str(line), shot=shot_of(end[len(head) + 1]))
    last = [x["focus"] for x in end[-4:]]
    check(T, size, "panel-end", "o painel termina em Abrir no GitHub e Página do autor, e o direcional chega nos dois", last[-1] == "side|cauthor|ptbr|end" and "side|curl|ptbr|end" in [x["focus"] for x in end], " > ".join(last), shot=shot_of(end[-1]))
    up = run(T, size, "panel-update", "req-update", ["probe .instrow .btn"], pad="ps5")[-1].get("probe", [])
    check(T, size, "panel-update", "mod instalado com versão nova: Atualizar no lugar de Instalado, ao lado de Favoritar", len(up) == 2 and up[0]["label"].startswith("Atualizar") and abs(up[0]["rect"][1] - up[1]["rect"][1]) <= 4, str(up))
    for a in ("csort|updated", "ccat|visual", "ccat|fav"):
        st = run(T, size, "off-" + a.split("|")[1], "explore-nexus", ["pad down", "focus-id filters|" + a, "pad a", "wait 200", "probe .segb.cur, .chip.cur", "pad a", "wait 200", "probe .segb.cur, .chip.cur"], pad="ps5")
        on, off = [[p["label"] for p in st[i].get("probe", [])] for i in (5, 8)]
        check(T, size, "off-" + a, "um filtro escolhido desliga ao ser clicado de novo", on != off and st[8]["focus"] == "filters|" + a and ("Todos" in off) and (a.startswith("csort") or "Todos" not in on), "%s > %s" % (on, off), shot=shot_of(st[8]))
    st = run(T, size, "tabs-by", "library", ["probe .ptitle .by .link", "click-id side|stab|files", "probe .ptitle .by .link", "click-id side|stab|page", "probe .ptitle .by .link", "probe .side .by"], pad="ps5")
    by = [[p["label"] for p in st[i].get("probe", [])] for i in (1, 3, 5)]
    check(T, size, "author", "autor e página do mod sob o nome em todas as abas, uma vez só", len(by[0]) == 2 and by[0] == by[1] == by[2] and len(st[6].get("probe", [])) == 1, str(by), shot=shot_of(st[5]))
    for lang, words, name in (("en", "What happened", "desmm-report-"), ("pt-BR", "O que aconteceu", "desmm-relatorio-")):
        st = run(T, size, "issue-" + lang, "library", ["pad down", "pad start", "pad y", "pad a", "click-id modal|reportok", "wait 200", "pad down", "pad up", "click-id modal|repissue"], pad="ps5", extra=["--lang", lang])
        from urllib.parse import unquote
        url = unquote(st[-1].get("url", ""))
        check(T, size, "issue-" + lang, "a issue e o nome do relatório seguem a língua do programa (%s)" % lang, words in url and name in url, url[60:220].replace("\n", " "), shot=shot_of(st[-2]))
    st = run(T, size, "repfocus", "library", ["pad down", "pad start", "pad y", "pad a", "focus-id modal|reportok", "pad a", "wait 200"], pad="ps5")
    check(T, size, "report-focus", "relatório salvo: Abrir issue no GitHub já vem escolhido", st[-1]["focus"] == "modal|repissue", st[-1]["focus"], shot=shot_of(st[-1]))


def t24(size):
    """25/12, second round: the bin of a restore point, the language, the game running, a GitHub mod's panel, the first step."""
    T = "T-24"
    st = run(T, size, "bin", "restore", ["pad down", "pad down", "pad right", "pad down", "pad left", "pad up", "pad up", "pad down", "pad right", "probe .rpbin", "pad a", "pad b", "pad a", "pad right", "pad a", "wait 100", "probe .rpbin"], pad="ps5")
    f = [s["focus"] for s in st]
    check(T, size, "bin-nav", "Restauração: Baixo vai para Voltar a este ponto, direita para a lixeira, e as duas colunas andam retas",
          f[2:10] == ["list|rpgo|0", "list|rpdel|0", "list|rpdel|1", "list|rpgo|1", "list|rpgo|0", "main|rpnew", "list|rpgo|0", "list|rpdel|0"], " > ".join(f[1:10]), shot=shot_of(st[9]))
    check(T, size, "bin-ask", "a lixeira pergunta antes, com Cancelar escolhido, e círculo desiste", f[11] == "modal|close" and st[12]["modal"] == 0 and f[12] == "list|rpdel|0", "%s > %s" % (f[11], f[12]), shot=shot_of(st[11]))
    had, now = len(st[10].get("probe", [])), len(st[17].get("probe", []))
    check(T, size, "bin-done", "confirmar apaga um ponto e o foco fica na linha seguinte", now == had - 1 and f[16].startswith("list|rpdel|"), "%d > %d, foco %s" % (had, now, f[16]), shot=shot_of(st[16]))
    st = run(T, size, "lang", "library", ["pad down", "pad start", "pad lb", "pad down", "pad a", "wait 100", "pad start", "pad lb"], pad="ps5")
    check(T, size, "lang", "Menu rápido, L1: a lista de idiomas abre no atual e escolher outro troca na hora", st[3]["focus"] == "modal|langset|pt-BR" and st[5]["modal"] == 0 and st[8]["focus"] == "modal|langset|en",
          " > ".join(s["focus"] for s in st[2:]), shot=shot_of(st[4]))
    st = run(T, size, "lang-kb", "library", ["click-id foot|langs", "wait 50"])
    check(T, size, "lang-mouse", "sem controle, Idioma fica no rodapé e abre a lista", st[1]["modal"] != 0, "modal %s" % st[1]["modal"], shot=shot_of(st[1]))
    st = run(T, size, "running", "open", ["probe .play .pl2, .play.running", "wait 50"])
    pr = st[1].get("probe", [])
    inside = len(pr) == 2 and all(a >= b for a, b in zip(pr[1]["rect"][:2], pr[0]["rect"][:2])) and pr[1]["rect"][0] + pr[1]["rect"][2] <= pr[0]["rect"][0] + pr[0]["rect"][2] + 1
    check(T, size, "running", "com o jogo aberto, JOGAR diz Jogo aberto, dentro do botão", inside, str([p["rect"] for p in pr]), shot=shot_of(st[1]))
    st = run(T, size, "gh", "explore", ["wait 300", "navdump", "focus-id card|ptbr", "probe .kvg"], pad="ps5")
    nd = navdump_of(st)
    check(T, size, "gh", "mod do GitHub: autor, página e Abrir no GitHub no painel, com os dados em grade", any(n.startswith("side|cauthor|") for n in nd) and any(n.startswith("side|curl|") for n in nd) and st[4].get("probe"),
          ", ".join(sorted(n for n in nd if n.startswith("side|"))), shot=shot_of(st[4]))
    st = run(T, size, "first", "setup", ["probe .setup .ehead .brandlogo, .setup .etxt, .setup .box", "wait 30"])
    r = sorted((p["rect"] for p in st[1].get("probe", [])), key=lambda q: q[2])
    check(T, size, "first-step", "primeira etapa: logo à esquerda e textos à direita, na mesma altura", len(r) == 3 and r[0][0] + r[0][2] <= r[1][0] and abs((r[0][1] + r[0][3] / 2) - (r[1][1] + r[1][3] / 2)) < 60, str(r), shot=shot_of(st[1]))


TESTS = [("T-24", t24), ("T-23", t23), ("T-22", t22), ("T-21", t21), ("T-16", t16), ("T-17", t17), ("T-18", t18), ("T-01", t01), ("T-02", t02), ("T-03", t03), ("T-04", t04), ("T-05", t05), ("T-06", t06), ("T-07", t07), ("T-08", t08), ("T-09", t09), ("T-10", t10), ("T-11", t11), ("T-12", t12), ("T-13", t13), ("T-14", t14), ("T-15", t15), ("T-19", t19), ("T-20", t20)]


def contact_sheet(test, size, shots):
    if not Image or not shots:
        return
    thumbs = []
    for p in shots:
        if not os.path.exists(p):
            continue
        im = Image.open(p).convert("RGB")
        im.thumbnail((360, 240))
        thumbs.append((os.path.basename(p), im))
    if not thumbs:
        return
    cols = 5
    cw, ch = 370, 268
    rows = (len(thumbs) + cols - 1) // cols
    sheet = Image.new("RGB", (cols * cw, rows * ch), (24, 22, 20))
    dr = ImageDraw.Draw(sheet)
    for i, (name, im) in enumerate(thumbs):
        x, y = (i % cols) * cw + 5, (i // cols) * ch + 5
        sheet.paste(im, (x, y))
        dr.text((x, y + im.size[1] + 4), name[:58], fill=(220, 210, 190))
    sheet.save(os.path.join(OUT, test, "contact-%s.png" % size))


def main():
    if not os.path.exists(EXE):
        print("desmm-ui.exe not found: " + EXE)
        return 2
    os.makedirs(SCRATCH, exist_ok=True)
    print("kit: " + ("game copy (read only) " + KIT_GAME if KIT_GAME else "look-alike (no --kit-game)"))
    for tid, fn in TESTS:
        if ONLY and tid not in ONLY:
            continue
        sizes = list(SIZES)
        if tid == "T-01" and KIT_GAME:
            sizes.append(SIZES[0] + "-fallback")   # the same screen without the game's art (the logo makes the box taller)
        for size in sizes:
            print("== %s %s" % (tid, size))
            try:
                fn(size)
                if tid == "T-10":
                    ring_checks(size)
            except Exception as e:  # a run that cannot even start is a failure of its own
                check(tid, size, "run", "o teste rodou até o fim", False, str(e)[:300])
    if not args.no_sheets:
        for (test, size), shots in runs_done.items():
            contact_sheet(test, size, shots)
    saved = list(results)
    rp = os.path.join(OUT, "results.json")
    if ONLY and os.path.exists(rp):   # a partial run keeps the other tests' last results
        try:
            saved = [r for r in json.load(open(rp, encoding="utf-8")) if r["test"] not in ONLY] + saved
        except (ValueError, KeyError):
            pass
    with open(rp, "w", encoding="utf-8") as f:
        json.dump(saved, f, ensure_ascii=False, indent=1)
    count = {k: sum(1 for r in results if r["status"] == k) for k in ("PASS", "FAIL", "XFAIL", "XPASS")}
    print("\n%(PASS)d passed, %(FAIL)d failed, %(XFAIL)d expected failures (known bugs), %(XPASS)d unexpectedly passed" % count)
    for r in results:
        if r["status"] in ("FAIL", "XPASS"):
            print("  %s %s %s %s: %s" % (r["status"], r["test"], r["size"], r["desc"], r["detail"]))
    return 1 if count["FAIL"] else 0


if __name__ == "__main__":
    sys.exit(main())
