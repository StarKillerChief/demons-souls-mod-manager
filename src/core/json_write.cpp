// SPDX-License-Identifier: MIT
#include <cstdio>

#include "desmm/json.hpp"

namespace desmm {

Json& Json::set(std::string key, Json value) {
    if (type != Type::Object) {
        type = Type::Object;
        object.clear();
    }
    for (auto& kv : object)
        if (kv.first == key) {
            kv.second = std::move(value);
            return *this;
        }
    object.emplace_back(std::move(key), std::move(value));
    return *this;
}

Json& Json::push(Json value) {
    if (type != Type::Array) {
        type = Type::Array;
        array.clear();
    }
    array.push_back(std::move(value));
    return *this;
}

namespace {

void write_string(std::string& o, const std::string& s) {
    o.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) {
                    char b[8];
                    std::snprintf(b, sizeof b, "\\u%04x", unsigned(c));
                    o += b;
                } else {
                    o.push_back(char(c));
                }
        }
    }
    o.push_back('"');
}

void write_value(std::string& o, const Json& j, int indent, int level) {
    auto nl = [&](int lv) {
        if (indent <= 0) return;
        o.push_back('\n');
        o.append(size_t(indent * lv), ' ');
    };
    switch (j.type) {
        case Json::Type::Null: o += "null"; break;
        case Json::Type::Bool: o += j.boolean ? "true" : "false"; break;
        case Json::Type::Number:
            if (j.is_integer) {
                o += std::to_string(j.integer);
            } else {
                char b[40];
                std::snprintf(b, sizeof b, "%.15g", j.number);
                o += b;
            }
            break;
        case Json::Type::String: write_string(o, j.string); break;
        case Json::Type::Array:
            if (j.array.empty()) { o += "[]"; break; }
            o.push_back('[');
            for (size_t i = 0; i < j.array.size(); ++i) {
                if (i) o.push_back(',');
                nl(level + 1);
                write_value(o, j.array[i], indent, level + 1);
            }
            nl(level);
            o.push_back(']');
            break;
        case Json::Type::Object:
            if (j.object.empty()) { o += "{}"; break; }
            o.push_back('{');
            for (size_t i = 0; i < j.object.size(); ++i) {
                if (i) o.push_back(',');
                nl(level + 1);
                write_string(o, j.object[i].first);
                o += indent > 0 ? ": " : ":";
                write_value(o, j.object[i].second, indent, level + 1);
            }
            nl(level);
            o.push_back('}');
            break;
    }
}

}  // namespace

std::string Json::dump(int indent) const {
    std::string o;
    write_value(o, *this, indent, 0);
    return o;
}

}  // namespace desmm
