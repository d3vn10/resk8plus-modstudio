#include "dbobject.hpp"

#include <stdexcept>
#include <string>

namespace reskate::sdk::detail {

Field read_field(std::string_view& remaining, unsigned depth) {
    const auto encoded = remaining;
    const auto take = [&remaining](std::size_t size) {
        if (size > remaining.size()) {
            throw std::runtime_error("truncated DbObject field");
        }
        const auto data = remaining.substr(0, size);
        remaining.remove_prefix(size);
        return data;
    };
    const auto read_size = [&take] {
        std::uint32_t result = 0;
        for (unsigned shift = 0; shift < 32; shift += 7) {
            const auto byte = static_cast<std::uint8_t>(take(1).front());
            if (shift == 28 && byte > 0x0f) {
                throw std::runtime_error("invalid DbObject size");
            }
            result |= static_cast<std::uint32_t>(byte & 0x7f) << shift;
            if ((byte & 0x80) == 0) {
                return result;
            }
        }
        throw std::runtime_error("invalid DbObject size");
    };

    if (depth > 64) {
        throw std::runtime_error("DbObject nesting exceeds 64 levels");
    }
    const auto tag = static_cast<std::uint8_t>(take(1).front());
    Field field{static_cast<FieldType>(tag & 0x7f), {}, {}, {}, {}};
    if ((tag & 0x80) == 0) {
        const auto end = remaining.find('\0');
        if (end == std::string_view::npos || end == 0) {
            throw std::runtime_error("unterminated DbObject field name");
        }
        field.name = take(end + 1).substr(0, end);
    }
    switch (field.type) {
    case FieldType::List:
    case FieldType::Object: {
        auto children = take(read_size());
        if (children.empty() || children.back() != '\0') {
            throw std::runtime_error("missing DbObject container terminator");
        }
        children.remove_suffix(1);
        while (!children.empty()) {
            field.children.push_back(read_field(children, depth + 1));
        }
        break;
    }
    case FieldType::String:
        field.bytes = take(read_size());
        if (field.bytes.empty() || field.bytes.find('\0') != field.bytes.size() - 1) {
            throw std::runtime_error("invalid DbObject string");
        }
        field.bytes.remove_suffix(1);
        break;
    case FieldType::Blob: field.bytes = take(read_size()); break;
    case FieldType::Bool: field.bytes = take(1); break;
    case FieldType::Int32:
    case FieldType::Float: field.bytes = take(4); break;
    case FieldType::Int64:
    case FieldType::Double: field.bytes = take(8); break;
    case FieldType::Guid: field.bytes = take(16); break;
    case FieldType::Sha1: field.bytes = take(20); break;
    default: throw std::runtime_error("unsupported DbObject field tag " + std::to_string(tag));
    }
    field.encoded = encoded.substr(0, encoded.size() - remaining.size());
    return field;
}

}  // namespace reskate::sdk::detail
