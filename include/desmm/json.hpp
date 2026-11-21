// SPDX-License-Identifier: MIT
// A small strict JSON DOM: reader (RFC 8259, UTF-8, depth and size limits) and writer. Object keys keep insertion
// order, so written files are stable and diff-friendly. Reader adapted from the BOLETARIA mod platform core (MIT).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "desmm/error.hpp"

namespace desmm {

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool boolean = false;
    double number = 0;
    bool is_integer = false;
    int64_t integer = 0;
    std::string string;
    std::vector<Json> array;
    std::vector<std::pair<std::string, Json>> object;

    Json() = default;
    static Json null() { return Json(); }
    static Json boolean_(bool b) { Json j; j.type = Type::Bool; j.boolean = b; return j; }
    static Json integer_(int64_t v) { Json j; j.type = Type::Number; j.is_integer = true; j.integer = v; j.number = double(v); return j; }
    static Json number_(double v) { Json j; j.type = Type::Number; j.number = v; return j; }
    static Json string_(std::string s) { Json j; j.type = Type::String; j.string = std::move(s); return j; }
    static Json array_() { Json j; j.type = Type::Array; return j; }
    static Json object_() { Json j; j.type = Type::Object; return j; }

    bool is_null() const { return type == Type::Null; }
    bool is_string() const { return type == Type::String; }
    bool is_array() const { return type == Type::Array; }
    bool is_object() const { return type == Type::Object; }
    /// Member lookup; nullptr when absent or not an object.
    const Json* get(std::string_view key) const;
    std::string str(std::string_view key, std::string fallback = {}) const;
    int64_t int_or(std::string_view key, int64_t fallback = 0) const;
    bool bool_or(std::string_view key, bool fallback = false) const;

    /// Builders: turn this value into an object / array as needed.
    Json& set(std::string key, Json value);
    Json& set(std::string key, const char* v) { return set(std::move(key), string_(v)); }
    Json& set(std::string key, const std::string& v) { return set(std::move(key), string_(v)); }
    Json& set(std::string key, bool v) { return set(std::move(key), boolean_(v)); }
    Json& set(std::string key, int v) { return set(std::move(key), integer_(v)); }
    Json& set(std::string key, int64_t v) { return set(std::move(key), integer_(v)); }
    Json& set(std::string key, uint64_t v) { return set(std::move(key), integer_(int64_t(v))); }
    Json& set(std::string key, double v) { return set(std::move(key), number_(v)); }
    Json& push(Json value);
    Json& push(const std::string& v) { return push(string_(v)); }

    /// `indent` 0 = compact.
    std::string dump(int indent = 0) const;
    /// `max_size` guards memory; nesting deeper than 64 is rejected.
    static Result<Json> parse(std::string_view text, size_t max_size = 32u << 20);
};

}  // namespace desmm
