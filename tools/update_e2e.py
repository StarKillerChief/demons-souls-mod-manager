#!/usr/bin/env python3
"""End-to-end checks of the Mod Manager replacing itself, on sandbox copies against a fake release server on 127.0.0.1.

    python tools/update_e2e.py --build <build>/Release --out <sandbox folder> [--only newer,badhash]

Every case copies the built program into its own folder (with spaces and accents in the path), serves made-up GitHub
releases, and drives the real program in snapshot mode (no window): check, confirm, download, verify, close, updater,
reopen. APPDATA, LOCALAPPDATA and USERPROFILE point into the sandbox for the program and everything it starts, so nothing
of the player's is read or written and nothing on the network is contacted.
"""
import argparse
import getpass
import hashlib
import http.server
import json
import os
import shutil
import subprocess
import sys
import threading
import time
import zipfile

MANAGER = "StarKillerChief/demons-souls-mod-manager"
SOULBRANDT = "JonathanDC64/Soulbrandt"
NEW_MARK = b"\r\n-- the new build --"

ap = argparse.ArgumentParser()
ap.add_argument("--build", required=True)
ap.add_argument("--out", required=True)
ap.add_argument("--only", default="")
args = ap.parse_args()
BUILD = os.path.abspath(args.build)
OUT = os.path.abspath(args.out)
ONLY = set(s for s in args.only.split(",") if s)
failures = []


def check(case, what, ok, detail=""):
    print("  %-4s %-10s %s%s" % ("PASS" if ok else "FAIL", case, what, "" if ok or not detail else " -- " + detail))
    if not ok:
        failures.append(case + ": " + what)


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self):
        super().__init__(("127.0.0.1", 0), Handler)
        self.files, self.cut, self.seen = {}, set(), []

    @property
    def base(self):
        return "http://127.0.0.1:%d" % self.server_address[1]


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        path = self.path.split("?")[0]
        self.server.seen.append(path)
        body = self.server.files.get(path)
        if body is None:
            self.send_response(404)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if path in self.server.cut:   # the connection drops half way, every time
            self.wfile.write(body[: len(body) // 2])
            self.close_connection = True
            return
        self.wfile.write(body)


def release(server, tag, assets, prerelease=False):
    return {"tag_name": tag, "name": tag, "body": "", "published_at": "2026-12-01T00:00:00Z", "prerelease": prerelease, "draft": False,
            "assets": [{"name": n, "browser_download_url": server.base + "/dl/" + n, "size": len(server.files["/dl/" + n]), "digest": None, "content_type": "application/zip"} for n in assets]}


def publish(server, work, version, new_exe, tag=None, prerelease=False, bad_hash=False, cut=False):
    package = os.path.join(work, "package.zip")
    with zipfile.ZipFile(package, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("desmm-ui.exe", new_exe)
        for root, _, files in os.walk(os.path.join(BUILD, "assets")):
            for f in files:
                p = os.path.join(root, f)
                z.write(p, os.path.relpath(p, BUILD).replace("\\", "/"))
        z.writestr("assets/added-by-the-update.txt", version)
    data = open(package, "rb").read()
    name = "DemonsSoulsModManager-%s.zip" % version
    manifest = {"schema": 1, "version": version, "file": name, "size": len(data), "sha256": "0" * 64 if bad_hash else hashlib.sha256(data).hexdigest(),
                "notes": {"en": ["A change"], "pt-BR": ["Uma mudança"]}}
    server.files["/dl/" + name] = data
    server.files["/dl/desmm-update.json"] = json.dumps(manifest).encode()
    if cut:
        server.cut.add("/dl/" + name)
    server.files["/repos/%s/releases" % MANAGER] = json.dumps([release(server, tag or "v" + version, ["desmm-update.json", name], prerelease)]).encode()
    server.files["/repos/%s/releases" % SOULBRANDT] = json.dumps([release(server, "v0.3.0", []), release(server, "ffx-9", [])]).encode()


def tree(folder):
    """Every file of the program folder but the updater's own, with its hash."""
    out = {}
    for root, dirs, files in os.walk(folder):
        dirs[:] = [d for d in dirs if d != ".update"]
        for f in files:
            p = os.path.join(root, f)
            out[os.path.relpath(p, folder).replace("\\", "/")] = hashlib.sha256(open(p, "rb").read()).hexdigest()
    return out


class Case:
    def __init__(self, name):
        self.name = name
        self.root = os.path.join(OUT, name)
        shutil.rmtree(self.root, ignore_errors=True)
        self.work = os.path.join(self.root, "server")
        self.program = os.path.join(self.root, "Pasta do programa ção é")
        self.data = os.path.join(self.root, "data")
        home = os.path.join(self.root, "home")
        for d in (self.work, self.program, self.data, home, os.path.join(self.root, "mods"), os.path.join(self.root, "soulbrandt", "setup")):
            os.makedirs(d, exist_ok=True)
        # a throw-away Soulbrandt 0.2.0 (the release file and the stand-in program built with the tests); it is never started
        open(os.path.join(self.root, "soulbrandt", "setup", "release-info.txt"), "w").write("version=0.2.0\nexe=desmm-fake-soulbrandt.exe\n")
        shutil.copy2(os.path.join(BUILD, "desmm_fake_soulbrandt.exe"), os.path.join(self.root, "soulbrandt", "desmm-fake-soulbrandt.exe"))
        shutil.copy2(os.path.join(BUILD, "desmm-ui.exe"), self.program)
        shutil.copytree(os.path.join(BUILD, "assets"), os.path.join(self.program, "assets"))
        for f, text in (("settings.txt", "mine\n"), ("nexus.key", "made-up, never a real key\n"), ("notes of mine.txt", "keep\n")):
            open(os.path.join(self.program, f), "w").write(text)
        self.env = dict(os.environ, APPDATA=home, LOCALAPPDATA=home, USERPROFILE=home, DESMM_SETTINGS=os.path.join(home, "settings.txt"), DESMM_SNAPSHOT_RENDERER="software")
        self.shot = os.path.join(self.root, "reopened.png")
        self.first = os.path.join(self.root, "first.png")
        self.exe = os.path.join(self.program, "desmm-ui.exe")
        self.old_exe = open(self.exe, "rb").read()

    def run(self, server_base, actions="selfupd,selfgo", screen="library"):
        cmd = [self.exe, "--snapshot", self.first, "--update-shot", self.shot, "--real", "--screen", screen, "--size", "1280x720", "--lang", "pt-BR",
               "--mods", os.path.join(self.root, "mods"), "--data", self.data, "--program", os.path.join(self.root, "soulbrandt"),
               "--update-test-server", server_base, "--kit-dir", os.path.join(self.root, "kit")]
        if actions:
            cmd += ["--do", actions]
        return subprocess.run(cmd, env=self.env, capture_output=True, text=True, errors="replace", timeout=90, stdin=subprocess.DEVNULL)

    def journal(self):
        try:
            return json.load(open(os.path.join(self.program, ".update", "journal.json"), encoding="utf-8"))
        except (OSError, ValueError):
            return {}

    def wait_updater(self, seconds=90):
        """Until the updater has written how it ended (it runs after the program closed)."""
        end = time.time() + seconds
        while time.time() < end:
            state = self.journal().get("state", "")
            if state in ("done", "rolled_back") and os.path.exists(self.shot):
                time.sleep(1.5)   # the last process is closing
                return state
            # the old program, opened again after a roll back, tidies the folder away as soon as the updater has ended
            if os.path.exists(self.shot) and not os.path.exists(os.path.join(self.program, ".update")):
                return "cleaned"
            time.sleep(0.2)
        return self.journal().get("state", "(nothing)")


def serve():
    s = Server()
    threading.Thread(target=s.serve_forever, daemon=True).start()
    return s


def players_files_kept(c):
    return all(open(os.path.join(c.program, f)).read() == t for f, t in (("settings.txt", "mine\n"), ("nexus.key", "made-up, never a real key\n"), ("notes of mine.txt", "keep\n")))


def newer():
    c, s = Case("newer"), serve()
    publish(s, c.work, "0.2.0", c.old_exe + NEW_MARK)
    r = c.run(s.base)
    check(c.name, "the program closed by itself", r.returncode == 0, r.stderr[-300:])
    state = c.wait_updater()
    check(c.name, "the updater finished", state == "done", state)
    check(c.name, "the program on disk is the new one", open(c.exe, "rb").read().endswith(NEW_MARK))
    check(c.name, "the package's new file is there", os.path.exists(os.path.join(c.program, "assets", "added-by-the-update.txt")))
    check(c.name, "settings, key and other files are untouched", players_files_kept(c))
    check(c.name, "it opened again by itself", os.path.exists(c.shot))
    c.run(s.base, actions="")
    check(c.name, "the next start tidies the work folder", not os.path.exists(os.path.join(c.program, ".update")))
    s.shutdown()


def nothing_changes(name, expect_dialog=True, **how):
    c, s = Case(name), serve()
    version = how.pop("version", "0.2.0")
    publish(s, c.work, version, c.old_exe + NEW_MARK, **how)
    before = tree(c.program)
    r = c.run(s.base)
    time.sleep(1)
    check(name, "the program answered", r.returncode == 0, r.stderr[-300:])
    check(name, "nothing of the program changed", tree(c.program) == before)
    check(name, "no update was left staged or done", c.journal().get("state", "") in ("",), str(c.journal()))
    check(name, "it did not reopen", not os.path.exists(c.shot))
    asked = any(p.endswith(".zip") for p in s.seen)
    check(name, "the package was %s" % ("downloaded" if expect_dialog else "not downloaded"), asked == expect_dialog, str(s.seen))
    s.shutdown()


def failed_start():
    c, s = Case("rollback"), serve()
    broken = open(os.path.join(BUILD, "desmm.exe"), "rb").read()   # a real program that never says it started
    publish(s, c.work, "0.2.0", broken)
    before = tree(c.program)
    r = c.run(s.base)
    check(c.name, "the program closed by itself", r.returncode == 0, r.stderr[-300:])
    state = c.wait_updater()
    check(c.name, "the updater rolled back", state in ("rolled_back", "cleaned"), state)
    check(c.name, "the program is the old one again", tree(c.program) == before, str(set(tree(c.program).items()) ^ set(before.items()))[:300])
    check(c.name, "the old one was opened again", os.path.exists(c.shot))
    s.shutdown()


def offline():
    c = Case("offline")
    before = tree(c.program)
    r = c.run("http://127.0.0.1:9", actions="selfupd,selfgo")
    check(c.name, "the program opens and says nothing", r.returncode == 0 and os.path.exists(c.first), r.stderr[-300:])
    check(c.name, "nothing changed", tree(c.program) == before and not os.path.exists(os.path.join(c.program, ".update")))


def read_only():
    c, s = Case("readonly"), serve()
    publish(s, c.work, "0.2.0", c.old_exe + NEW_MARK)
    before = tree(c.program)
    me = getpass.getuser()
    deny = subprocess.run(["icacls", c.program, "/deny", me + ":(WD,AD)"], capture_output=True, timeout=30, stdin=subprocess.DEVNULL)
    try:
        check(c.name, "the sandbox folder was made read only", deny.returncode == 0)
        r = c.run(s.base)
        check(c.name, "the program answered without asking for more rights", r.returncode == 0, r.stderr[-300:])
        check(c.name, "nothing changed", tree(c.program) == before and not os.path.exists(c.shot))
    finally:
        subprocess.run(["icacls", c.program, "/remove:d", me], capture_output=True, timeout=30, stdin=subprocess.DEVNULL)
    s.shutdown()


CASES = {
    "newer": newer,
    "same": lambda: nothing_changes("same", False, version="0.1.0"),
    "older": lambda: nothing_changes("older", False, version="0.0.9"),
    "prerelease": lambda: nothing_changes("prerelease", False, prerelease=True),
    "badhash": lambda: nothing_changes("badhash", True, bad_hash=True),
    "cut": lambda: nothing_changes("cut", True, cut=True),
    "rollback": failed_start,
    "offline": offline,
    "readonly": read_only,
}

os.makedirs(OUT, exist_ok=True)
for name, fn in CASES.items():
    if ONLY and name not in ONLY:
        continue
    print("== " + name)
    try:
        fn()
    except Exception as e:
        check(name, "the case ran to the end", False, repr(e)[:300])
print("\n%d failed" % len(failures))
sys.exit(1 if failures else 0)
