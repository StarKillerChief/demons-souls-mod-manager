#!/usr/bin/env python3
"""Lists the screens of the game's menu layout file (menu/menu.drb, PS3 build) and the texture rectangles each sprite uses.

    python tools/drb_dump.py <USRDIR>/menu/menu.drb [out.txt]

It only reads the file you give it and prints names, sizes and numbers (no game data is kept anywhere). This is how the pieces of
the interface kit were identified (docs/ui-kit.md): the dialog "R03-10" lists "R03_frame" as its frame, whose nine sprites are
rectangles of the texture Menu03; the first-start brightness screen "T07-00" lists its plates and rules, and so on.

File layout (big endian; a chunk is: tag written reversed, size, count, 4 zero bytes, data): STR (UTF-16BE names), TEXI (textures:
name, path), SHPR (shape records: for a Sprite the destination rectangle, then the texture rectangle l,t,r,b and the texture index),
SHAP (8 bytes per element: type name, offset in SHPR), DLGO (32 bytes per element: name, index into SHAP), DLG (64 bytes per
screen: name, ..., element count at word 8, size at word 11 as width<<16 | height).
"""
import struct
import sys


def main():
    d = open(sys.argv[1], "rb").read()
    out = open(sys.argv[2], "w", encoding="utf-8") if len(sys.argv) > 2 else sys.stdout
    chunks = {}
    pos = 0x10
    while pos + 16 <= len(d):
        tag = d[pos:pos + 4][::-1].rstrip(b"\0").decode("ascii", "replace")
        size, count = struct.unpack(">II", d[pos + 4:pos + 12])
        chunks[tag] = (pos + 16, size, count)
        if tag == "END":
            break
        pos += 16 + size
    strs = {}
    st, sz, _ = chunks["STR"]
    seg = d[st:st + sz]
    p = 0
    while p < len(seg):
        e = p
        while e + 1 < len(seg) and not (seg[e] == 0 and seg[e + 1] == 0):
            e += 2
        strs[p] = seg[p:e].decode("utf-16-be", "replace")
        p = e + 2
    name = lambda o: strs.get(o, "?%d" % o)
    ti, _, tn = chunks["TEXI"]
    tex = [name(struct.unpack(">I", d[ti + 16 * i:ti + 16 * i + 4])[0]) for i in range(tn)]
    shap, shpr, dlgo, dlg = chunks["SHAP"][0], chunks["SHPR"][0], chunks["DLGO"][0], chunks["DLG"][0]
    first = 0
    for i in range(chunks["DLG"][2]):
        w = struct.unpack(">16I", d[dlg + 64 * i:dlg + 64 * i + 64])
        count = w[8]
        out.write("== %s  size %dx%d  elements %d\n" % (name(w[0]), (w[11] >> 16) & 0xFFFF, w[11] & 0xFFFF, count))
        for j in range(count):
            e = struct.unpack(">8I", d[dlgo + 32 * (first + j):dlgo + 32 * (first + j) + 32])
            t, o = struct.unpack(">2I", d[shap + 8 * (e[1] // 8):shap + 8 * (e[1] // 8) + 8])
            kind = name(t)
            line = "  %s [%s]" % (name(e[0]), kind)
            if kind == "Sprite":
                rec = d[shpr + o:shpr + o + 0x20]
                l, tp, r, b = struct.unpack(">4H", rec[8:16])
                ti_ = struct.unpack(">H", rec[16:18])[0]
                line += " texture=%s rect=(%d,%d,%d,%d)" % (tex[ti_] if ti_ < len(tex) else ti_, l, tp, r, b)
            out.write(line + "\n")
        first += count


if __name__ == "__main__":
    main()
