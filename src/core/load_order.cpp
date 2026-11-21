// SPDX-License-Identifier: MIT
#include "desmm/load_order.hpp"

#include <algorithm>
#include <fstream>
#include <set>

#include "desmm/util.hpp"

namespace fs = std::filesystem;

namespace desmm {

ParsedOrder parse_load_order(std::string_view text) {
    ParsedOrder out;
    if (text.size() >= 3 && text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);
    std::set<std::string> seen;
    size_t pos = 0;
    while (pos <= text.size()) {
        const size_t nl = text.find('\n', pos);
        std::string line(text.substr(pos, nl == std::string_view::npos ? std::string_view::npos : nl - pos));
        pos = nl == std::string_view::npos ? text.size() + 1 : nl + 1;
        // trailing CR, spaces and tabs are not part of a name
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        const size_t a = line.find_first_not_of(" \t");
        if (a == std::string::npos || line[a] == '#') continue;
        const size_t b = line.find_first_of(" \t", a);
        std::string word = ascii_lower(line.substr(a, b == std::string::npos ? std::string::npos : b - a));
        if ((word != "on" && word != "off") || b == std::string::npos) {
            ++out.unknown_lines;
            continue;
        }
        const size_t c = line.find_first_not_of(" \t", b);
        if (c == std::string::npos) {
            ++out.unknown_lines;
            continue;
        }
        std::string name = line.substr(c);
        if (!seen.insert(name).second) {
            out.duplicates.push_back(name);
            continue;
        }
        out.entries.push_back({std::move(name), word == "on"});
    }
    return out;
}

std::vector<OrderEntry> resolve_order(const ParsedOrder& parsed, const std::vector<std::string>& folders, std::vector<std::string>* dropped) {
    std::set<std::string> present(folders.begin(), folders.end());
    std::set<std::string> listed;
    std::vector<OrderEntry> out;
    for (const OrderEntry& e : parsed.entries) {
        if (present.count(e.name)) {
            listed.insert(e.name);
            out.push_back(e);
        } else if (dropped) {
            dropped->push_back(e.name);
        }
    }
    for (const std::string& f : folders)
        if (!listed.count(f)) out.push_back({f, false});
    return out;
}

std::string format_load_order(const std::vector<OrderEntry>& order) {
    std::string s =
        "# The mods, the first one first. When two mods that are on change the same file, the higher one wins.\n"
        "# One line per mod: \"on\" or \"off\", a space, then the mod's folder name.\n"
        "# Written by the Demon's Souls mod manager; the game's Mods window writes this file too.\n";
    for (const OrderEntry& e : order) {
        s += e.on ? "on " : "off ";
        s += e.name;
        s += '\n';
    }
    return s;
}

Result<std::vector<OrderEntry>> read_order(const fs::path& mods_dir, ParsedOrder* parsed_out, std::vector<std::string>* dropped) {
    ParsedOrder parsed;
    std::error_code ec;
    const fs::path file = mods_dir / kOrderFileName;
    if (fs::exists(file, ec)) {
        auto text = read_text_file(file, 8u << 20);
        if (!text.ok()) return text.error();
        parsed = parse_load_order(text.value());
    }
    auto order = resolve_order(parsed, subfolder_names(mods_dir), dropped);
    if (parsed_out) *parsed_out = std::move(parsed);
    return order;
}

Status write_order(const fs::path& mods_dir, const std::vector<OrderEntry>& order) { return write_order_text(mods_dir, format_load_order(order)); }

Status write_order_text(const fs::path& mods_dir, std::string_view body) {
    std::error_code ec;
    fs::create_directories(mods_dir, ec);
    const fs::path file = mods_dir / kOrderFileName;
    fs::path part = file;
    part += ".new";  // the same temporary name the game uses
    {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        if (!out) return make_error(ErrorCode::IoError, path_to_utf8(file), "The mod order file could not be written.", "Check that the mods folder is writable.");
        out.write(body.data(), std::streamsize(body.size()));
        out.flush();
        if (!out) {
            out.close();
            fs::remove(part, ec);
            return make_error(ErrorCode::IoError, path_to_utf8(file), "The mod order file could not be written. The disk may be full.", "Free some disk space and try again.");
        }
    }
    if (auto st = rename_retry(part, file); !st.ok()) {
        fs::remove(part, ec);
        return st;
    }
    return ok_status();
}

namespace {
Diagnostic no_such_mod(const std::string& name) {
    return make_error(ErrorCode::NotFound, name, "There is no mod named \"" + name + "\" in the mods folder.", "Refresh the list and try again.");
}
}  // namespace

Result<std::vector<OrderEntry>> order_set_enabled(std::vector<OrderEntry> order, const std::string& name, bool on) {
    for (OrderEntry& e : order)
        if (e.name == name) {
            e.on = on;
            return order;
        }
    return no_such_mod(name);
}

Result<std::vector<OrderEntry>> order_move(std::vector<OrderEntry> order, const std::string& name, const MoveSpec& spec) {
    size_t i = 0;
    while (i < order.size() && order[i].name != name) ++i;
    if (i == order.size()) return no_such_mod(name);
    OrderEntry e = order[i];
    order.erase(order.begin() + std::ptrdiff_t(i));
    size_t to = i;
    switch (spec.kind) {
        case MoveSpec::Kind::Up: to = spec.amount > i ? 0 : i - spec.amount; break;
        case MoveSpec::Kind::Down: to = std::min(order.size(), i + spec.amount); break;
        case MoveSpec::Kind::Top: to = 0; break;
        case MoveSpec::Kind::Bottom: to = order.size(); break;
        case MoveSpec::Kind::ToIndex: to = std::min(order.size(), spec.amount); break;
    }
    order.insert(order.begin() + std::ptrdiff_t(to), std::move(e));
    return order;
}

}  // namespace desmm
