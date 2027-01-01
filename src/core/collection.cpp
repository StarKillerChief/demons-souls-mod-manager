// SPDX-License-Identifier: MIT
#include "desmm/collection.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>

#include "desmm/util.hpp"
#include "miniz.h"

namespace desmm {

// --- LText ----------------------------------------------------------------------------------------------------------

void LText::set(const std::string& lang, const std::string& text) {
    for (auto& p : by_lang)
        if (p.first == lang) {
            p.second = text;
            return;
        }
    by_lang.emplace_back(lang, text);
}

std::string LText::get(const std::string& lang) const {
    auto find = [&](const std::string& l) -> const std::string* {
        for (const auto& p : by_lang)
            if (ascii_lower(p.first) == ascii_lower(l) && !p.second.empty()) return &p.second;
        return nullptr;
    };
    if (const auto* s = find(lang)) return *s;
    const size_t dash = lang.find('-');
    if (dash != std::string::npos)
        if (const auto* s = find(lang.substr(0, dash))) return *s;
    // "pt" asked, "pt-BR" there
    for (const auto& p : by_lang)
        if (ascii_lower(p.first).compare(0, lang.size() + 1, ascii_lower(lang) + "-") == 0 && !p.second.empty()) return p.second;
    if (const auto* s = find("en")) return *s;
    for (const auto& p : by_lang)
        if (!p.second.empty()) return p.second;
    return {};
}

// --- JSON -----------------------------------------------------------------------------------------------------------

namespace {

bool https_link(const std::string& s) { return s.size() > 8 && s.size() <= 300 && s.compare(0, 8, "https://") == 0 && s.find_first_of(" \t\r\n\"<>") == std::string::npos; }

std::string clean_text(const std::string& s, size_t max) {
    std::string o;
    for (unsigned char c : s)
        if (c >= 0x20 && c != 0x7f) o.push_back(char(c));
        else if (c == '\n') o.push_back('\n');
    if (!is_valid_utf8(o)) return {};
    if (o.size() > max) {
        o.resize(max);
        while (!o.empty() && (static_cast<unsigned char>(o.back()) & 0xC0) == 0x80) o.pop_back();
    }
    return o;
}

Json item_json(const CollectionItem& it) {
    Json j = Json::object_();
    if (!it.id.empty()) j.set("id", it.id);
    j.set("name", it.name);
    if (!it.version.empty()) j.set("version", it.version);
    if (!it.variant.empty()) j.set("variant", it.variant);
    if (!it.extras.empty()) {
        Json e = Json::array_();
        for (const auto& x : it.extras) e.push(x);
        j.set("extras", std::move(e));
    }
    if (!it.options.empty()) j.set("options", it.options);
    j.set("on", it.on);
    if (!it.homepage.empty()) j.set("homepage", it.homepage);
    return j;
}

}  // namespace

Json collection_to_json(const Collection& c) {
    Json j = Json::object_();
    if (!c.id.empty()) j.set("id", c.id);
    j.set("name", c.name);
    if (!c.author.empty()) j.set("author", c.author);
    if (!c.description.empty()) {
        Json d = Json::object_();
        for (const auto& p : c.description.by_lang) d.set(p.first, p.second);
        j.set("description", std::move(d));
    }
    Json items = Json::array_();
    for (const auto& it : c.items) items.push(item_json(it));
    j.set("items", std::move(items));
    return j;
}

Result<Collection> collection_from_json(const Json& j) {
    if (!j.is_object()) return make_error(ErrorCode::InvalidArgument, "collection", "This is not a collection.", "Check that it is a collection file or code.");
    Collection c;
    c.id = clean_text(j.str("id"), 64);
    c.name = clean_text(j.str("name"), 120);
    c.author = clean_text(j.str("author"), 80);
    if (const Json* d = j.get("description")) {
        if (d->is_string()) c.description.set("en", clean_text(d->string, 2000));
        else if (d->is_object())
            for (const auto& [lang, v] : d->object)
                if (v.is_string() && lang.size() <= 12) c.description.set(lang, clean_text(v.string, 2000));
    }
    const Json* items = j.get("items");
    if (!items || !items->is_array()) return make_error(ErrorCode::InvalidArgument, "collection", "This collection has no list of mods.", "Check that it is a collection file or code.");
    for (const Json& e : items->array) {
        if (!e.is_object()) continue;
        CollectionItem it;
        it.id = clean_text(e.str("id"), 64);
        it.name = clean_text(e.str("name"), 100);
        it.version = clean_text(e.str("version"), 64);
        it.variant = clean_text(e.str("variant"), 64);
        it.options = clean_text(e.str("options"), 200);
        it.on = e.bool_or("on", true);
        const std::string hp = e.str("homepage");
        if (https_link(hp)) it.homepage = hp;
        if (const Json* x = e.get("extras"); x && x->is_array())
            for (const Json& v : x->array)
                if (v.is_string() && !v.string.empty() && v.string.size() <= 64) it.extras.push_back(v.string);
        if (it.id.empty() && it.name.empty()) continue;
        if (it.name.empty()) it.name = it.id;
        c.items.push_back(std::move(it));
    }
    if (auto st = validate_collection(c); !st.ok()) return st.error();
    return c;
}

Status validate_collection(const Collection& c) {
    if (c.items.empty()) return make_error(ErrorCode::InvalidArgument, c.name, "This collection has no mods in it.", "");
    if (c.items.size() > 500) return make_error(ErrorCode::InvalidArgument, c.name, "This collection has too many mods (more than 500).", "");
    return ok_status();
}

std::string collection_to_file_text(const Collection& c) {
    Json root = Json::object_();
    root.set("format", "desmm-collection");
    root.set("version", 1);
    Json body = collection_to_json(c);
    for (auto& [k, v] : body.object) root.set(k, std::move(v));
    return root.dump(2) + "\n";
}

Result<Collection> collection_from_file_text(const std::string& text) {
    auto j = Json::parse(text, 4u << 20);
    if (!j.ok()) return make_error(ErrorCode::InvalidArgument, "collection", "This file is not a collection: it could not be read.", "Choose a collection file made by this program.");
    const std::string fmt = j->str("format");
    if (!fmt.empty() && fmt != "desmm-collection") return make_error(ErrorCode::InvalidArgument, "collection", "This file is not a collection from this program.", "");
    return collection_from_json(j.value());
}

// --- the short code -------------------------------------------------------------------------------------------------
// payload = [format byte 1][raw deflate of the text][CRC-16 of the bytes before it], written in Crockford base32.
// The text: first line the collection's name; then one line per mod, tab separated: id, name, version, variant,
// extras (comma separated), options, "1" / "0" for on, homepage. Empty fields stay empty.

namespace {

const char kAlphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

uint16_t crc16(const uint8_t* p, size_t n) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < n; ++i) {
        crc = uint16_t(crc ^ (uint16_t(p[i]) << 8));
        for (int b = 0; b < 8; ++b) crc = (crc & 0x8000) ? uint16_t((crc << 1) ^ 0x1021) : uint16_t(crc << 1);
    }
    return crc;
}

std::string base32_encode(const std::vector<uint8_t>& in) {
    std::string out;
    uint32_t buf = 0;
    int bits = 0;
    for (uint8_t b : in) {
        buf = (buf << 8) | b;
        bits += 8;
        while (bits >= 5) {
            out.push_back(kAlphabet[(buf >> (bits - 5)) & 31]);
            bits -= 5;
        }
        buf &= (1u << bits) - 1;
    }
    if (bits) out.push_back(kAlphabet[(buf << (5 - bits)) & 31]);
    return out;
}

bool base32_decode(const std::string& in, std::vector<uint8_t>& out) {
    out.clear();
    uint32_t buf = 0;
    int bits = 0;
    for (char ch : in) {
        char c = char(std::toupper((unsigned char)ch));
        if (c == 'O') c = '0';
        if (c == 'I' || c == 'L') c = '1';
        const char* p = c ? std::strchr(kAlphabet, c) : nullptr;
        if (!p) return false;
        buf = (buf << 5) | uint32_t(p - kAlphabet);
        bits += 5;
        if (bits >= 8) {
            out.push_back(uint8_t((buf >> (bits - 8)) & 0xFF));
            bits -= 8;
        }
        buf &= (1u << bits) - 1;
    }
    return true;
}

std::string join(const std::vector<std::string>& v, char sep) {
    std::string o;
    for (size_t i = 0; i < v.size(); ++i) o += (i ? std::string(1, sep) : std::string()) + v[i];
    return o;
}

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    size_t i = 0;
    for (;;) {
        const size_t j = s.find(sep, i);
        if (j == std::string::npos) {
            out.push_back(s.substr(i));
            return out;
        }
        out.push_back(s.substr(i, j - i));
        i = j + 1;
    }
}

std::string no_tabs(std::string s) {
    for (char& c : s)
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return s;
}

}  // namespace

std::string collection_to_code(const Collection& c) {
    std::string text = no_tabs(c.name) + "\n";
    for (const auto& it : c.items) {
        std::vector<std::string> extras;
        for (const auto& e : it.extras) extras.push_back(no_tabs(e));
        // a catalog mod's name comes from the catalog on the other side: the code carries it only for the others
        // (a Nexus mod is in no catalog: its page is rebuilt from its id, but its name travels)
        const bool nexus = it.id.compare(0, 6, "nexus-") == 0;
        text += no_tabs(it.id) + "\t" + no_tabs(it.id.empty() || nexus ? it.name : std::string()) + "\t" + no_tabs(it.version) + "\t" + no_tabs(it.variant) + "\t" + join(extras, ',') + "\t" + no_tabs(it.options) + "\t" +
                (it.on ? "1" : "0") + "\t" + (it.id.empty() ? no_tabs(it.homepage) : std::string()) + "\n";
    }
    std::vector<uint8_t> comp(text.size() + text.size() / 8 + 64);
    const int flags = 1024;   // 1024 probes; no TDEFL_WRITE_ZLIB_HEADER: raw deflate
    const size_t n = tdefl_compress_mem_to_mem(comp.data(), comp.size(), text.data(), text.size(), flags);
    if (n == 0) return {};
    comp.resize(n);
    std::vector<uint8_t> payload;
    payload.push_back(1);
    payload.insert(payload.end(), comp.begin(), comp.end());
    const uint16_t crc = crc16(payload.data(), payload.size());
    payload.push_back(uint8_t(crc >> 8));
    payload.push_back(uint8_t(crc & 0xFF));
    const std::string raw = base32_encode(payload);
    std::string out = "DES";
    for (size_t i = 0; i < raw.size(); i += 4) out += "-" + raw.substr(i, 4);
    return out.size() <= kMaxCodeLength ? out : std::string();
}

Result<Collection> collection_from_any(const std::string& text) {
    size_t i = 0;
    while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
    if (i < text.size() && text[i] == '{') return collection_from_file_text(text);
    return collection_from_code(text);
}

Result<Collection> collection_from_code(const std::string& code) {
    const Diagnostic bad = make_error(ErrorCode::InvalidArgument, "collection", "This collection code could not be read. It may have lost a character when it was copied.",
                                      "Ask for the code again, or use the collection file.");
    std::string up;
    for (char c : code)
        if (c != '-' && !std::isspace((unsigned char)c)) up.push_back(char(std::toupper((unsigned char)c)));
    if (up.size() < 8 || up.size() > 2000) return bad;
    std::vector<uint8_t> payload;
    auto try_decode = [&](const std::string& str) -> bool {
        if (!base32_decode(str, payload) || payload.size() < 4 || payload[0] != 1) return false;
        const uint16_t want = uint16_t((payload[payload.size() - 2] << 8) | payload.back());
        return crc16(payload.data(), payload.size() - 2) == want;
    };
    bool ok = false;
    if (up.compare(0, 3, "DES") == 0) ok = try_decode(up.substr(3));
    if (!ok) ok = try_decode(up);
    if (!ok) return bad;
    std::string text(256u << 10, '\0');   // a code may say no more than this, whatever it unpacks to
    const size_t got = tinfl_decompress_mem_to_mem(text.data(), text.size(), payload.data() + 1, payload.size() - 3, 0);
    if (got == TINFL_DECOMPRESS_MEM_TO_MEM_FAILED) return bad;
    text.resize(got);
    Collection c;
    const auto lines = split(text, '\n');
    if (lines.empty()) return bad;
    c.name = clean_text(lines[0], 120);
    for (size_t i = 1; i < lines.size(); ++i) {
        if (lines[i].empty()) continue;
        const auto f = split(lines[i], '\t');
        if (f.size() < 7) return bad;
        CollectionItem it;
        it.id = clean_text(f[0], 64);
        it.name = clean_text(f[1], 100);
        it.version = clean_text(f[2], 64);
        it.variant = clean_text(f[3], 64);
        if (!f[4].empty()) it.extras = split(clean_text(f[4], 400), ',');
        it.options = clean_text(f[5], 200);
        it.on = f[6] != "0";
        if (f.size() > 7 && https_link(f[7])) it.homepage = f[7];
        if (it.name.empty()) it.name = it.id;
        if (it.id.empty() && it.name.empty()) continue;
        c.items.push_back(std::move(it));
    }
    if (auto st = validate_collection(c); !st.ok()) return bad;
    return c;
}

}  // namespace desmm
