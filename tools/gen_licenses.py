#!/usr/bin/env python3
"""Regenerates assets/licenses/third-party.txt: the licence and notice texts of everything compiled into or shipped with the
program, copied from the pinned source trees outside the repository (cmake/ArchivePins.cmake, cmake/UiPins.cmake), from
third_party/ and from assets/fonts/. The About box shows this file. Run:  python -I tools/gen_licenses.py
"""
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
ARCH = Path("C:/BoletariaWork/deps/archive")
UI = Path("C:/BoletariaWork/deps/ui")
WEBVIEW2 = Path("C:/BoletariaWork/deps/webview2/microsoft.web.webview2.1.0.4402.50.nupkg")


def read(p):
    return Path(p).read_text(encoding="utf-8", errors="replace").replace("\r\n", "\n").strip()


def nupkg(name):
    with zipfile.ZipFile(WEBVIEW2) as z:
        return z.read(name).decode("utf-8-sig", errors="replace").replace("\r\n", "\n").strip()


def stb_notice(p):
    s = read(p)
    i = s.index("This software is available under 2 licenses")
    # the notice sits between two lines of dashes at the end of the header
    start = s.rfind("\n-----", 0, i)
    return s[start:].strip("-\n ")


def zlib_notice(p):
    s = read(p)
    i = s.index("Copyright notice:") if "Copyright notice:" in s else 0
    return s[i:]


SECTIONS = [
    ("libarchive 3.8.12 (.7z and .rar reading)", "BSD-2-Clause; see the file notes", "github.com/libarchive/libarchive",
     lambda: read(ARCH / "libarchive-v3.8.12/COPYING")),
    ("zlib 1.3.2", "zlib licence", "github.com/madler/zlib", lambda: read(ARCH / "zlib-v1.3.2/LICENSE")),
    ("xz / liblzma 5.8.4", "BSD Zero Clause (0BSD) for liblzma", "github.com/tukaani-project/xz", lambda: read(ARCH / "xz-v5.8.4/COPYING.0BSD")),
    ("bzip2 1.0.8", "bzip2 licence (BSD-style)", "sourceware.org/bzip2", lambda: read(ARCH / "bzip2-1.0.8/LICENSE")),
    ("miniz 11.0.2", "MIT", "github.com/richgel999/miniz", lambda: read(REPO / "third_party/miniz/LICENSE")),
    ("stb_image and stb_image_write", "MIT or public domain, at your choice", "github.com/nothings/stb", lambda: stb_notice(REPO / "third_party/stb/stb_image.h")),
    ("RmlUi 6.3", "MIT", "github.com/mikke89/RmlUi", lambda: read(UI / "RmlUi-6.3/LICENSE.txt")),
    ("FreeType 2.14.3", "FreeType License (FTL)", "freetype.org", lambda: read(UI / "freetype-VER-2-14-3/docs/FTL.TXT")),
    ("SDL3 3.4.18", "zlib licence", "libsdl.org", lambda: read(UI / "SDL3-3.4.18/LICENSE.txt")),
    ("Microsoft WebView2 SDK 1.0.4402.50 (static loader)", "BSD-style (Microsoft)", "nuget.org/packages/Microsoft.Web.WebView2",
     lambda: nupkg("LICENSE.txt") + "\n\n" + nupkg("NOTICE.txt")),
    ("Old Standard TT (the font)", "SIL Open Font License 1.1", "github.com/google/fonts (ofl/oldstandardtt)", lambda: read(REPO / "assets/fonts/OFL-OldStandardTT.txt")),
]

out = [
    "Third-party licences / Licencas de terceiros",
    "",
    "This program is free software (MIT licence). It contains, or is built with, the components below. Their notices are reproduced",
    "as their licences ask. Portions of this software are copyright (c) The FreeType Project (www.freetype.org). All rights reserved.",
    "The UnRAR library is not used; RAR files are read by libarchive's own decoder.",
]
for name, kind, site, fn in SECTIONS:
    out += ["", "=" * 78, name, "Licence: " + kind, "Source: " + site, "=" * 78, "", fn()]
text = "\n".join(out) + "\n"
dest = REPO / "assets" / "licenses"
dest.mkdir(exist_ok=True)
(dest / "third-party.txt").write_text(text, encoding="utf-8", newline="\n")
print("wrote", dest / "third-party.txt", len(text), "bytes")
