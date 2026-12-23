// SPDX-License-Identifier: MIT
// The game's parameter tables, read and changed IN PLACE inside their archive: param/gameparam/*.parambnd.dcx is a BND3 of
// PARAM files, laid out as the game's own definitions say (paramdef/paramdef.paramdefbnd.dcx). Both are read from the
// player's copy, so no table layout is written into this program. Only values are changed: no row is added or removed and
// no byte moves, so the rest of the file is exactly the player's.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "desmm/error.hpp"

namespace desmm {

struct BndEntry {
    std::string name;   // the file name only (the archive's paths are those of the maker's computer)
    uint32_t id = 0;
    size_t offset = 0, size = 0;
};

/// The entries of a plain (decompressed) big-endian BND3.
Result<std::vector<BndEntry>> bnd3_entries(std::string_view bnd);

struct ParamField {
    std::string type;        // "s8" "u8" "s16" "u16" "s32" "u32" "f32" (other types are not addressable)
    size_t offset = 0;       // in the row
    unsigned bit_at = 0, bits = 0;   // bits != 0: a bit field
};

struct ParamLayout {
    std::map<std::string, ParamField> fields;
    size_t row_size = 0;
};

/// A PARAMDEF (Demon's Souls' format) to the offsets of its fields; `type_name` receives its PARAM type ("NPC_PARAM_ST").
Result<ParamLayout> paramdef_parse(std::string_view def, std::string* type_name = nullptr);

/// One parameter archive with the layouts that describe it, both as plain bytes.
class ParamSet {
public:
    static Result<ParamSet> open(std::string bnd, const std::string& paramdef_bnd);

    bool has_param(const std::string& param) const { return params_.count(param) != 0; }
    std::vector<uint32_t> rows(const std::string& param) const;   // ids in file order
    bool has_field(const std::string& param, const std::string& field) const;
    /// The value of an integer or bit field (s8..u32); false when the row or field is not there.
    bool get(const std::string& param, uint32_t row, const std::string& field, int64_t& out) const;
    bool get_float(const std::string& param, uint32_t row, const std::string& field, float& out) const;
    bool set(const std::string& param, uint32_t row, const std::string& field, int64_t value);
    bool set_float(const std::string& param, uint32_t row, const std::string& field, float value);
    const std::string& bytes() const { return bnd_; }
    size_t changed() const { return changed_; }   // set() / set_float() calls that changed bytes

private:
    struct Param {
        ParamLayout layout;
        std::map<uint32_t, size_t> row_at;   // id -> offset in bnd_
        std::vector<uint32_t> order;
    };
    const ParamField* locate(const std::string& param, uint32_t row, const std::string& field, size_t& at) const;
    std::string bnd_;
    std::map<std::string, Param> params_;   // "NpcParam" (the entry's name without .param)
    size_t changed_ = 0;
};

}  // namespace desmm
