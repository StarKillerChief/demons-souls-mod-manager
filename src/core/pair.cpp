// SPDX-License-Identifier: MIT
#include "desmm/pair.hpp"

#include <algorithm>
#include <cstring>

#include "desmm/texmerge.hpp"

namespace desmm {

const PairRecipe& builtin_pair_recipe() {
    // Checksums of files the manager itself builds from the two mods' downloads (each matched its author's own checksum).
    static const PairRecipe r = [] {
        PairRecipe p;
        p.archstones = {
            // release 0.3 "bug fixes" (the current download)
            {"warpmod_nocheat", {{"script/m02.luabnd.dcx.sdat", "1bf2e49777219d945036219e27800477cb074bc80467d287202b4903475cc12d"}, {"script/m03.luabnd.dcx.sdat", "40108e567b7097d9b64ee464ad74c803c2e81c00d6569f54c2e33b6c2f3d7968"}, {"script/m04.luabnd.dcx.sdat", "e565687721fdcc44591e282006adfe0f1eb6f63393bf63db77adba589b5ca3b7"}, {"script/m05.luabnd.dcx.sdat", "08bc41adcbf692026ecf4d2a2c6d0d8186e0b4fbfe1488581fb0b3f72378fe66"}, {"script/m06.luabnd.dcx.sdat", "cbe8b02374b018eb1774d55fc62a060db125e24a9fe4eba3d4a27e2d8bb33901"}}},
            {"warpmod_cheat", {{"script/m01.luabnd.dcx.sdat", "dd8bacbbaf1c231c8974157e94321f702f12537214cc4ed31d2b70b70399b395"}, {"script/m02.luabnd.dcx.sdat", "c9a2e9e7a5f0ed1019bcd8dfc3cab468f0cfd9df24787fb740af5232726dcf4f"}, {"script/m03.luabnd.dcx.sdat", "40108e567b7097d9b64ee464ad74c803c2e81c00d6569f54c2e33b6c2f3d7968"}, {"script/m04.luabnd.dcx.sdat", "e565687721fdcc44591e282006adfe0f1eb6f63393bf63db77adba589b5ca3b7"}, {"script/m05.luabnd.dcx.sdat", "08bc41adcbf692026ecf4d2a2c6d0d8186e0b4fbfe1488581fb0b3f72378fe66"}, {"script/m06.luabnd.dcx.sdat", "cbe8b02374b018eb1774d55fc62a060db125e24a9fe4eba3d4a27e2d8bb33901"}}},
            {"warpmod+_nocheat", {{"script/m01.luabnd.dcx.sdat", "64e6217f6cbad8b2a67617b10868f77b013bb00d1f21ae36ef3c7ce0f23b0d0c"}, {"script/m02.luabnd.dcx.sdat", "e4974e40970dd111533a4b9a05f8b12b9a0294f281ffdc1d539a67e1d7bcbc96"}, {"script/m03.luabnd.dcx.sdat", "b1f00e61c780736df639c3fba4cf0b92eafed1c93cb94240342bee265c468f2e"}, {"script/m04.luabnd.dcx.sdat", "dad82f90c5209358ad9e4fa907c2bdca3715a5345b6cedd8220f9b700c0f7f04"}, {"script/m05.luabnd.dcx.sdat", "ff03ec4e33a30568c7a641d63f4371d024ff3db66454f0ab2baabd3d21762ad0"}, {"script/m06.luabnd.dcx.sdat", "3dd49aba6b21dc6a6cc80fe9de1dce6b88cac3da8a6badbbedeab4f5a2a219f8"}, {"script/m08.luabnd.dcx.sdat", "d2544632931d4bdf846d5156fe85bb111671df6ef2ab8d30504031cbc1aec8e3"}}},
            {"warpmod+_cheat", {{"script/m01.luabnd.dcx.sdat", "b025dd624b43885255380ace419669ff426d36241ce5347c60bd9d21b5558208"}, {"script/m02.luabnd.dcx.sdat", "2b225585def4f49dc39c88e5351b65b5d8ff43713da4552e6824d0fba0723811"}, {"script/m03.luabnd.dcx.sdat", "b1f00e61c780736df639c3fba4cf0b92eafed1c93cb94240342bee265c468f2e"}, {"script/m04.luabnd.dcx.sdat", "dad82f90c5209358ad9e4fa907c2bdca3715a5345b6cedd8220f9b700c0f7f04"}, {"script/m05.luabnd.dcx.sdat", "ff03ec4e33a30568c7a641d63f4371d024ff3db66454f0ab2baabd3d21762ad0"}, {"script/m06.luabnd.dcx.sdat", "3dd49aba6b21dc6a6cc80fe9de1dce6b88cac3da8a6badbbedeab4f5a2a219f8"}, {"script/m08.luabnd.dcx.sdat", "d2544632931d4bdf846d5156fe85bb111671df6ef2ab8d30504031cbc1aec8e3"}}},
            // release 0.2b (the older DeSPatcher bundle)
            {"warpmod_a", {{"script/m02.luabnd.dcx.sdat", "4b57a77b897c1d7c7d24d283361d436674d79ec50ec7c62791661b170ac96dc2"}, {"script/m03.luabnd.dcx.sdat", "0ccfcdb7384641b8d06d7184e1cbac6852a741088643ac93888149b27e03dd3a"}, {"script/m04.luabnd.dcx.sdat", "849bee3f25b12cf2794803b0aba2c530e244aa7ee909b441a0ce9245615b7269"}, {"script/m05.luabnd.dcx.sdat", "07a054fdf8c34a229d89a289556b941bfb61e2c25c0161f9c0a842f5c33fdc8c"}, {"script/m06.luabnd.dcx.sdat", "3401b36714a93bb2852f624cfdd34587a5f7ff72a098d413e79217f5aa2a938d"}}},
            {"warpmod_b+_cheat", {{"script/m01.luabnd.dcx.sdat", "b025dd624b43885255380ace419669ff426d36241ce5347c60bd9d21b5558208"}, {"script/m02.luabnd.dcx.sdat", "a660c3d1c4df2aced12805b83a20cec1cedf72be73f306930cee9e7e29e7e74d"}, {"script/m03.luabnd.dcx.sdat", "b1f00e61c780736df639c3fba4cf0b92eafed1c93cb94240342bee265c468f2e"}, {"script/m04.luabnd.dcx.sdat", "dad82f90c5209358ad9e4fa907c2bdca3715a5345b6cedd8220f9b700c0f7f04"}, {"script/m05.luabnd.dcx.sdat", "ff03ec4e33a30568c7a641d63f4371d024ff3db66454f0ab2baabd3d21762ad0"}, {"script/m06.luabnd.dcx.sdat", "3dd49aba6b21dc6a6cc80fe9de1dce6b88cac3da8a6badbbedeab4f5a2a219f8"}, {"script/m08.luabnd.dcx.sdat", "d2544632931d4bdf846d5156fe85bb111671df6ef2ab8d30504031cbc1aec8e3"}}},
            {"warpmod_b+_nocheat", {{"script/m01.luabnd.dcx.sdat", "64e6217f6cbad8b2a67617b10868f77b013bb00d1f21ae36ef3c7ce0f23b0d0c"}, {"script/m02.luabnd.dcx.sdat", "392362797d8d1e3a4e97be3a7861287d11af8ba26f1723b71d143a0a667aebe2"}, {"script/m03.luabnd.dcx.sdat", "b1f00e61c780736df639c3fba4cf0b92eafed1c93cb94240342bee265c468f2e"}, {"script/m04.luabnd.dcx.sdat", "dad82f90c5209358ad9e4fa907c2bdca3715a5345b6cedd8220f9b700c0f7f04"}, {"script/m05.luabnd.dcx.sdat", "ff03ec4e33a30568c7a641d63f4371d024ff3db66454f0ab2baabd3d21762ad0"}, {"script/m06.luabnd.dcx.sdat", "3dd49aba6b21dc6a6cc80fe9de1dce6b88cac3da8a6badbbedeab4f5a2a219f8"}, {"script/m08.luabnd.dcx.sdat", "d2544632931d4bdf846d5156fe85bb111671df6ef2ab8d30504031cbc1aec8e3"}}},
            {"warpmod_b_cheat", {{"script/m02.luabnd.dcx.sdat", "93e4301ebae083fb5d1194197decbffe52df8a5cf547a1a280b0db47a44f5f88"}, {"script/m03.luabnd.dcx.sdat", "de75056087820e6484d92c7c31446bda5ea9c4c678d6995378655e5672d39c34"}, {"script/m04.luabnd.dcx.sdat", "8b8d94d8a8be4fde1c41d23ef1c08a935841409ecffc0e59d012164da56e28b1"}, {"script/m05.luabnd.dcx.sdat", "57bd7a0f29d626d68bd2850c2279985aab99d73480bf19d29a28288f661a4b89"}, {"script/m06.luabnd.dcx.sdat", "6e8946880870131e27c429b61e14097abeaf75ed04623cc85e73a649b1535402"}}},
            {"warpmod_b_nocheat", {{"script/m02.luabnd.dcx.sdat", "d5ee5d372d4c5dbb5207f120df20aeac02590ead090d0bc23568f4e8c9fbae52"}, {"script/m03.luabnd.dcx.sdat", "de75056087820e6484d92c7c31446bda5ea9c4c678d6995378655e5672d39c34"}, {"script/m04.luabnd.dcx.sdat", "8b8d94d8a8be4fde1c41d23ef1c08a935841409ecffc0e59d012164da56e28b1"}, {"script/m05.luabnd.dcx.sdat", "57bd7a0f29d626d68bd2850c2279985aab99d73480bf19d29a28288f661a4b89"}, {"script/m06.luabnd.dcx.sdat", "6e8946880870131e27c429b61e14097abeaf75ed04623cc85e73a649b1535402"}}}
        };
        p.ruler = {{"script/m01.luabnd.dcx.sdat", "3b2c066c7c4530d08caa3ef6296bec3fce4e27f4ae139d73362e4533cebac720"}, {"script/m02.luabnd.dcx.sdat", "5c9afc86aeb5980301705673f287e5a3b90b2ae90978931e01c9e7900bf8c596"}, {"script/m03.luabnd.dcx.sdat", "752d03968ba5e48a8a52a433af3ce44e64820601205372768f2b661ec6a5b421"}, {"script/m04.luabnd.dcx.sdat", "b28c4910716914e1e531fb1b6b7c1cc29a9df1a5e56f978583c2624ff61cbd0a"}, {"script/m05.luabnd.dcx.sdat", "a6dd26bf1935f07eb070fd9b418a666599120cc747508a9be38150bcdee47a33"}, {"script/m06.luabnd.dcx.sdat", "386e3186b5c7141907914f5c33ed55a745ab540413b25c4313bbb51a7e673364"}, {"script/m08.luabnd.dcx.sdat", "8d1130c39b93bc23fb6e7170e68d924f1ceb10b9241d4cb5763270c45fd176f1"}};
        p.authors_own = {"warpmod_b_cheat"};   // the ruler mod was made from this one
        // every other version that can be combined gets only the ruler's added lines ("+" versions use the ruler's action button)
        p.mergeable = {"warpmod_cheat", "warpmod_nocheat", "warpmod_a", "warpmod_b_nocheat"};
        p.base_version = {{"warpmod_cheat", "warpmod_cheat"}, {"warpmod_nocheat", "warpmod_cheat"}, {"warpmod_a", "warpmod_b_cheat"}, {"warpmod_b_nocheat", "warpmod_b_cheat"}};
        p.keeps_unlocks = {"warpmod_cheat"};
        // the ruler mod's m01 sets the flag that opens the archstones; its m01 and m08 also carry the warp code in the shared script
        p.unlock_files = {"script/m01.luabnd.dcx.sdat", "script/m08.luabnd.dcx.sdat"};
        p.unlock_lines = {"proxy:SetEventFlag( 8030 , true );"};
        return p;
    }();
    return r;
}

namespace {

std::vector<std::string> split_lines(const std::string& t) {
    std::vector<std::string> out;
    size_t a = 0;
    while (a < t.size()) {
        size_t b = t.find('\n', a);
        if (b == std::string::npos) b = t.size() - 1;
        out.push_back(t.substr(a, b + 1 - a));   // with its own line ending
        a = b + 1;
    }
    return out;
}

std::string trimmed_right(const std::string& s) {
    size_t n = s.size();
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) --n;
    return s.substr(0, n);
}
std::string trimmed(const std::string& s) {
    std::string t = trimmed_right(s);
    const size_t a = t.find_first_not_of(" \t");
    return a == std::string::npos ? std::string() : t.substr(a);
}

// Myers' shortest edit script: for every line of `a`, the line of `b` it is kept as, or -1.
bool match_lines(const std::vector<std::string>& a, const std::vector<std::string>& b, std::vector<int>* match) {
    const int n = int(a.size()), m = int(b.size());
    match->assign(size_t(n), -1);
    int pre = 0;
    while (pre < n && pre < m && a[size_t(pre)] == b[size_t(pre)]) (*match)[size_t(pre)] = pre, ++pre;
    int suf = 0;
    while (suf < n - pre && suf < m - pre && a[size_t(n - 1 - suf)] == b[size_t(m - 1 - suf)]) (*match)[size_t(n - 1 - suf)] = m - 1 - suf, ++suf;
    const int N = n - pre - suf, M = m - pre - suf;
    if (N == 0 || M == 0) return true;
    constexpr int kMaxD = 4000;   // more changes than this is not two versions of one script
    const int maxd = std::min(N + M, kMaxD);
    std::vector<std::vector<int>> trace;
    std::vector<int> v(size_t(2 * maxd + 3), 0);
    const int off = maxd + 1;
    int found = -1;
    for (int d = 0; d <= maxd && found < 0; ++d) {
        trace.emplace_back(v.begin() + (off - d - 1), v.begin() + (off + d + 2));   // k = -d-1 .. d+1
        for (int k = -d; k <= d; k += 2) {
            int x = (k == -d || (k != d && v[size_t(off + k - 1)] < v[size_t(off + k + 1)])) ? v[size_t(off + k + 1)] : v[size_t(off + k - 1)] + 1;
            int y = x - k;
            while (x < N && y < M && a[size_t(pre + x)] == b[size_t(pre + y)]) ++x, ++y;
            v[size_t(off + k)] = x;
            if (x >= N && y >= M) {
                found = d;
                break;
            }
        }
    }
    if (found < 0) return false;
    int x = N, y = M;
    for (int d = found; d > 0; --d) {
        const std::vector<int>& t = trace[size_t(d)];
        auto at = [&](int k) { return t[size_t(k + d + 1)]; };
        const int k = x - y;
        const int pk = (k == -d || (k != d && at(k - 1) < at(k + 1))) ? k + 1 : k - 1;
        const int px = at(pk), py = px - pk;
        while (x > px && y > py) {
            --x, --y;
            if (a[size_t(pre + x)] == b[size_t(pre + y)]) (*match)[size_t(pre + x)] = pre + y;
        }
        x = px, y = py;
    }
    while (x > 0 && y > 0) --x, --y, (*match)[size_t(pre + x)] = pre + y;
    return true;
}

Diagnostic cannot(const std::string& why) { return make_error(ErrorCode::ConvertMismatch, "combine", why, ""); }

uint32_t be32(const std::string& d, size_t o) {
    return (uint32_t(uint8_t(d[o])) << 24) | (uint32_t(uint8_t(d[o + 1])) << 16) | (uint32_t(uint8_t(d[o + 2])) << 8) | uint32_t(uint8_t(d[o + 3]));
}
void put32(std::string& d, size_t o, uint32_t v) {
    if (d.size() < 4 || o > d.size() - 4) return;   // bnd3_read keeps every entry's data after the table, so this never happens
    d[o] = char(v >> 24);
    d[o + 1] = char(v >> 16);
    d[o + 2] = char(v >> 8);
    d[o + 3] = char(v);
}

// The game's script archives: "BND3", format 0x2E, big endian; 24-byte entries (flags, size, offset, id, name, size).
constexpr size_t kHead = 32, kEntry = 24;

}  // namespace

Result<std::string> merge_added_lines(const std::string& base, const std::string& ours, const std::string& theirs, const std::set<std::string>& drop) {
    const std::vector<std::string> b = split_lines(base), o = split_lines(ours), t = split_lines(theirs);
    auto keys = [](const std::vector<std::string>& v) {
        std::vector<std::string> k;
        for (const std::string& s : v) k.push_back(trimmed_right(s));
        return k;
    };
    std::vector<int> to_theirs, to_ours;
    if (!match_lines(keys(b), keys(t), &to_theirs) || !match_lines(keys(b), keys(o), &to_ours)) return cannot("The two scripts are too different to combine.");

    // the blocks `theirs` adds: lines between two kept lines of `base` with no line of `base` taken out between them
    std::vector<std::pair<size_t, std::vector<std::string>>> blocks;   // (position in base, lines)
    size_t bi = 0, ti = 0;
    while (bi <= b.size()) {
        size_t nb = bi;
        while (nb < b.size() && to_theirs[nb] < 0) ++nb;
        const size_t nt = nb < b.size() ? size_t(to_theirs[nb]) : t.size();
        if (nb == bi && nt > ti) {
            std::vector<std::string> add(t.begin() + ptrdiff_t(ti), t.begin() + ptrdiff_t(nt));
            size_t at = bi;
            while (at < b.size() && trimmed_right(b[at]) == trimmed_right(add.front())) {   // slide the block down as far as it goes
                add.push_back(add.front());
                add.erase(add.begin());
                ++at;
            }
            blocks.emplace_back(at, std::move(add));
        }
        if (nb >= b.size()) break;
        bi = nb + 1;
        ti = nt + 1;
    }

    std::vector<std::vector<std::string>> insert_at(o.size() + 1);
    for (const auto& [at, lines] : blocks) {
        std::vector<std::string> keep;
        for (const std::string& l : lines)
            if (!drop.count(trimmed(l))) keep.push_back(l);
        bool blank = true;
        for (const std::string& l : keep) blank = blank && trimmed(l).empty();
        if (blank) continue;
        size_t pos = 0;
        if (at == b.size()) pos = o.size();
        else if (at == 0) pos = 0;
        else if (to_ours[at - 1] >= 0 && to_ours[at] == to_ours[at - 1] + 1) pos = size_t(to_ours[at]);
        else return cannot("The place for one of the added blocks is not in the other version.");
        insert_at[pos].insert(insert_at[pos].end(), keep.begin(), keep.end());
    }
    std::string out;
    for (size_t i = 0; i <= o.size(); ++i) {
        for (const std::string& l : insert_at[i]) {
            if (!out.empty() && out.back() != '\n') out += "\r\n";
            out += l;
        }
        if (i < o.size()) out += o[i];
    }
    return out;
}

Result<std::vector<Bnd3File>> bnd3_read(const std::string& d) {
    if (d.size() < kHead || std::memcmp(d.data(), "BND3", 4) != 0 || d[12] != 0x2E || d[13] != 1) return cannot("A script archive is not of the kind the game's are.");
    const uint32_t n = be32(d, 16);
    if (n == 0 || n > 4096 || kHead + size_t(n) * kEntry > d.size()) return cannot("A script archive has a broken table.");
    std::vector<Bnd3File> out;
    uint64_t taken = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const size_t e = kHead + size_t(i) * kEntry;
        const uint32_t size = be32(d, e + 4), off = be32(d, e + 8), name = be32(d, e + 16);
        const size_t name_end = name < d.size() ? d.find('\0', name) : std::string::npos;
        taken += size;
        if (off < kHead + size_t(n) * kEntry || uint64_t(off) + size > d.size() || name_end == std::string::npos || name_end - name > 512 || taken > uint64_t(d.size()) * 2) return cannot("A script archive has a broken entry.");
        out.push_back({std::string(d.c_str() + name), d.substr(off, size)});
    }
    return out;
}

Result<std::string> bnd3_replace(const std::string& d, const std::vector<Bnd3File>& files) {
    auto old = bnd3_read(d);
    if (!old.ok()) return old.error();
    if (old->size() != files.size()) return cannot("The script archives do not hold the same files.");
    size_t first = d.size();
    for (size_t i = 0; i < files.size(); ++i) first = std::min(first, size_t(be32(d, kHead + i * kEntry + 8)));
    std::string out = d.substr(0, first);
    for (size_t i = 0; i < files.size(); ++i) {
        const size_t e = kHead + i * kEntry;
        if (i && be32(d, e + 8) < be32(d, e - kEntry + 8)) return cannot("A script archive keeps its files out of order.");
        out.resize((out.size() + 15) / 16 * 16, '\0');
        put32(out, e + 4, uint32_t(files[i].data.size()));
        put32(out, e + 8, uint32_t(out.size()));
        put32(out, e + 20, uint32_t(files[i].data.size()));
        out += files[i].data;
    }
    return out;
}

Result<std::string> combine_script_archive(const std::string& base_archive, const std::string& ours_archive, const std::string& ruler_archive,
                                           const std::map<std::string, std::string>& script_bases, const std::set<std::string>& drop) {
    auto plain_base = dcx_decode(base_archive);
    auto plain_ours = dcx_decode(ours_archive);
    auto plain_ruler = dcx_decode(ruler_archive);
    if (!plain_base.ok()) return plain_base.error();
    if (!plain_ours.ok()) return plain_ours.error();
    if (!plain_ruler.ok()) return plain_ruler.error();
    auto base = bnd3_read(plain_base.value());
    auto ours = bnd3_read(plain_ours.value());
    auto ruler = bnd3_read(plain_ruler.value());
    if (!base.ok()) return base.error();
    if (!ours.ok()) return ours.error();
    if (!ruler.ok()) return ruler.error();
    if (base->size() != ours->size() || ruler->size() != ours->size()) return cannot("The script archives do not hold the same files.");
    std::vector<Bnd3File> out = ours.value();
    for (size_t i = 0; i < out.size(); ++i) {
        const Bnd3File& r = ruler->at(i);
        if (r.name != out[i].name || base->at(i).name != out[i].name) return cannot("The script archives do not hold the same files.");
        const auto sb = script_bases.find(r.name);
        const std::string& from = sb != script_bases.end() ? sb->second : base->at(i).data;
        if (r.data == from) continue;   // the ruler mod does not touch this script
        auto merged = merge_added_lines(from, out[i].data, r.data, drop);
        if (!merged.ok()) return merged.error();
        out[i].data = std::move(merged.value());
    }
    auto packed = bnd3_replace(plain_ours.value(), out);
    if (!packed.ok()) return packed.error();
    return dcx_encode_edge(packed.value());
}

}  // namespace desmm
