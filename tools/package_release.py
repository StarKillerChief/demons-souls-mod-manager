#!/usr/bin/env python3
"""Makes the two files a release of the Mod Manager needs for its own updater: the .zip and desmm-update.json.

    python tools/package_release.py --build <build>/Release --version 0.2 --notes notes.json --out <dir>

notes.json: {"en": ["..."], "pt-BR": ["..."]}, at most four short lines each are shown. It only writes files: publishing the
release (both files as assets of a stable, non pre-release tag "v<version>") is done by hand.
"""
import argparse
import hashlib
import json
import pathlib
import re
import sys
import zipfile

PROGRAMS = ["desmm-ui.exe", "desmm.exe"]
FOLDERS = ["assets", "docs", "licenses"]
# files of a person's own: they must never be in a package (the updater refuses one that has them)
NEVER = {"settings.txt", "portable.txt", "nexus.key", "nexus.session", "load_order.txt", "state.json"}


def wanted(build: pathlib.Path):
    for name in PROGRAMS:
        p = build / name
        if p.is_file():
            yield p, name
        elif name == "desmm-ui.exe":
            sys.exit("no desmm-ui.exe in %s" % build)
    for p in sorted(build.iterdir()):
        low = p.name.lower()
        if p.is_file() and (low.endswith(".dll") or low.startswith(("license", "notice", "readme", "third_party"))):
            yield p, p.name
    for folder in FOLDERS:
        for p in sorted((build / folder).rglob("*")):
            if p.is_file():
                yield p, p.relative_to(build).as_posix()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", required=True, type=pathlib.Path)
    ap.add_argument("--version", required=True)
    ap.add_argument("--notes", required=True, type=pathlib.Path)
    ap.add_argument("--out", required=True, type=pathlib.Path)
    a = ap.parse_args()
    if not re.fullmatch(r"\d+(\.\d+){1,3}", a.version):
        sys.exit("the version of a stable release is numbers and dots: %r" % a.version)
    notes = json.loads(a.notes.read_text(encoding="utf-8"))
    for lang in ("en", "pt-BR"):
        if not notes.get(lang) or not all(isinstance(s, str) and s for s in notes[lang]):
            sys.exit("notes need a list of lines under %r" % lang)
    a.out.mkdir(parents=True, exist_ok=True)
    name = "DemonsSoulsModManager-%s.zip" % a.version
    target = a.out / name
    with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for path, arc in wanted(a.build):
            if pathlib.PurePosixPath(arc).name.lower() in NEVER:
                sys.exit("refusing to pack %s" % arc)
            z.write(path, arc)
    data = target.read_bytes()
    manifest = {"schema": 1, "version": a.version, "file": name, "size": len(data), "sha256": hashlib.sha256(data).hexdigest(),
                "notes": {"en": notes["en"], "pt-BR": notes["pt-BR"]}}
    (a.out / "desmm-update.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print("%s  %d bytes  sha256 %s" % (target, len(data), manifest["sha256"]))


if __name__ == "__main__":
    main()
