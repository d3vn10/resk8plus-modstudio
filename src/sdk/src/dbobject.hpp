#pragma once

#include <algorithm>
#include <cstdint>
#include <string_view>
#include <vector>

namespace reskate::sdk::detail {

enum class FieldType : std::uint8_t {
    List = 1,
    Object = 2,
    Bool = 6,
    String = 7,
    Int32 = 8,
    Int64 = 9,
    Float = 10,
    Double = 11,
    Guid = 15,
    Sha1 = 16,
    Blob = 19,
};

struct Field {
    FieldType type;
    std::string_view name;
    std::string_view bytes;
    std::vector<Field> children;
    std::string_view encoded;

    const Field* find(std::string_view key) const {
        const auto it = std::ranges::find(children, key, &Field::name);
        return it == children.end() ? nullptr : &*it;
    }
};

inline std::uint32_t read_le32(std::string_view bytes) {
    std::uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i) {
        value |= static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[i])) << (i * 8);
    }
    return value;
}

Field read_field(std::string_view& remaining, unsigned depth = 0);

}  // namespace reskate::sdk::detail
