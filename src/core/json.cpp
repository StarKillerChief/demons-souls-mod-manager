// SPDX-License-Identifier: MIT
#include "desmm/json.hpp"

#include <cstdlib>

#include "desmm/util.hpp"

namespace desmm {

const Json* Json::get(std::string_view key) const {
    if (type != Type::Object) return nullptr;
    for (const auto& [k, v] : object)
        if (k == key) return &v;
    return nullptr;
}
std::string Json::str(std::string_view key, std::string fallback) const {
    const Json* j = get(key);
    return j && j->is_string() ? j->string : fallback;
}
int64_t Json::int_or(std::string_view key, int64_t fallback) const {
    const Json* j = get(key);
    return j && j->type == Type::Number && j->is_integer ? j->integer : fallback;
}
bool Json::bool_or(std::string_view key, bool fallback) const {
    const Json* j = get(key);
    return j && j->type == Type::Bool ? j->boolean : fallback;
}

namespace {

struct Parser {
    std::string_view s;
    size_t p = 0;
    std::string err;

    bool fail(const char* m) {
        if (err.empty()) err = std::string(m) + " at byte " + std::to_string(p);
        return false;
    }
    void ws() {
        while (p < s.size() && (s[p] == ' ' || s[p] == '\t' || s[p] == '\n' || s[p] == '\r')) ++p;
    }
    bool lit(const char* w, size_t n) {
        if (s.substr(p, n) != std::string_view(w, n)) return fail("invalid literal");
        p += n;
        return true;
    }
    static void put_utf8(std::string& o, uint32_t cp) {
        if (cp < 0x80) {
            o.push_back(char(cp));
        } else if (cp < 0x800) {
            o.push_back(char(0xC0 | (cp >> 6)));
            o.push_back(char(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            o.push_back(char(0xE0 | (cp >> 12)));
            o.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
            o.push_back(char(0x80 | (cp & 0x3F)));
        } else {
            o.push_back(char(0xF0 | (cp >> 18)));
            o.push_back(char(0x80 | ((cp >> 12) & 0x3F)));
            o.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
            o.push_back(char(0x80 | (cp & 0x3F)));
        }
    }
    bool hex4(uint32_t& v) {
        if (p + 4 > s.size()) return fail("short unicode escape");
        v = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = s[p++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= uint32_t(c - '0');
            else if (c >= 'a' && c <= 'f') v |= uint32_t(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= uint32_t(c - 'A' + 10);
            else return fail("bad unicode escape");
        }
        return true;
    }
    bool string_(std::string& out) {
        ++p;  // opening quote
        for (;;) {
            if (p >= s.size()) return fail("unterminated string");
            const unsigned char c = static_cast<unsigned char>(s[p++]);
            if (c == '"') return true;
            if (c < 0x20) return fail("control character in string");
            if (c != '\\') {
                out.push_back(char(c));
                continue;
            }
            if (p >= s.size()) return fail("unterminated escape");
            const char e = s[p++];
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp;
                    if (!hex4(cp)) return false;
                    if (cp >= 0xD800 && cp < 0xDC00) {
                        uint32_t lo;
                        if (s.substr(p, 2) != "\\u") return fail("lone surrogate");
                        p += 2;
                        if (!hex4(lo) || lo < 0xDC00 || lo > 0xDFFF) return fail("bad surrogate pair");
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        return fail("lone surrogate");
                    }
                    put_utf8(out, cp);
                    break;
                }
                default: return fail("bad escape");
            }
        }
    }
    bool value(Json& j, int depth) {
        if (depth > 64) return fail("nested too deeply");
        ws();
        if (p >= s.size()) return fail("unexpected end");
        const char c = s[p];
        if (c == '{') {
            j.type = Json::Type::Object;
            ++p;
            ws();
            if (p < s.size() && s[p] == '}') { ++p; return true; }
            for (;;) {
                ws();
                if (p >= s.size() || s[p] != '"') return fail("expected a key");
                std::string k;
                if (!string_(k)) return false;
                ws();
                if (p >= s.size() || s[p] != ':') return fail("expected ':'");
                ++p;
                Json v;
                if (!value(v, depth + 1)) return false;
                j.object.emplace_back(std::move(k), std::move(v));
                ws();
                if (p < s.size() && s[p] == ',') { ++p; continue; }
                if (p < s.size() && s[p] == '}') { ++p; return true; }
                return fail("expected ',' or '}'");
            }
        }
        if (c == '[') {
            j.type = Json::Type::Array;
            ++p;
            ws();
            if (p < s.size() && s[p] == ']') { ++p; return true; }
            for (;;) {
                Json v;
                if (!value(v, depth + 1)) return false;
                j.array.push_back(std::move(v));
                ws();
                if (p < s.size() && s[p] == ',') { ++p; continue; }
                if (p < s.size() && s[p] == ']') { ++p; return true; }
                return fail("expected ',' or ']'");
            }
        }
        if (c == '"') { j.type = Json::Type::String; return string_(j.string); }
        if (c == 't') { j.type = Json::Type::Bool; j.boolean = true; return lit("true", 4); }
        if (c == 'f') { j.type = Json::Type::Bool; return lit("false", 5); }
        if (c == 'n') return lit("null", 4);
        if (c == '-' || (c >= '0' && c <= '9')) {
            const size_t start = p;
            if (s[p] == '-') ++p;
            if (p >= s.size() || s[p] < '0' || s[p] > '9') return fail("bad number");
            if (s[p] == '0' && p + 1 < s.size() && s[p + 1] >= '0' && s[p + 1] <= '9') return fail("leading zero");
            while (p < s.size() && s[p] >= '0' && s[p] <= '9') ++p;
            bool integral = true;
            if (p < s.size() && s[p] == '.') {
                integral = false;
                ++p;
                if (p >= s.size() || s[p] < '0' || s[p] > '9') return fail("bad fraction");
                while (p < s.size() && s[p] >= '0' && s[p] <= '9') ++p;
            }
            if (p < s.size() && (s[p] == 'e' || s[p] == 'E')) {
                integral = false;
                ++p;
                if (p < s.size() && (s[p] == '+' || s[p] == '-')) ++p;
                if (p >= s.size() || s[p] < '0' || s[p] > '9') return fail("bad exponent");
                while (p < s.size() && s[p] >= '0' && s[p] <= '9') ++p;
            }
            const std::string t(s.substr(start, p - start));
            j.type = Json::Type::Number;
            j.number = std::strtod(t.c_str(), nullptr);
            if (integral && t.size() <= 18) {
                j.is_integer = true;
                j.integer = std::strtoll(t.c_str(), nullptr, 10);
            }
            return true;
        }
        return fail("unexpected character");
    }
};

}  // namespace

Result<Json> Json::parse(std::string_view text, size_t max_size) {
    if (text.size() > max_size)
        return make_error(ErrorCode::InvalidArgument, "json", "The JSON text is larger than the allowed maximum.", "Report it to whoever made the file.");
    if (text.size() >= 3 && text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);
    if (!is_valid_utf8(text))
        return make_error(ErrorCode::InvalidArgument, "json", "The JSON text is not valid UTF-8 text.", "Report it to whoever made the file.");
    Parser ps{text, 0, {}};
    Json j;
    if (!ps.value(j, 0))
        return make_error(ErrorCode::InvalidArgument, "json", "The JSON text could not be read: " + ps.err + ".", "Try again, or report it to whoever made the file.");
    ps.ws();
    if (ps.p != text.size()) return make_error(ErrorCode::InvalidArgument, "json", "The JSON text has extra data after its end.", "Report it to whoever made the file.");
    return j;
}

}  // namespace desmm
