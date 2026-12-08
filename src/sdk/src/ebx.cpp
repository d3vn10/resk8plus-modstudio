#include "reskate/sdk/ebx.hpp"

#include <algorithm>
#include <bit>
#include <iomanip>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

namespace reskate::sdk {

core::Result<std::vector<EbxChunk>> inspect_ebx(std::span<const char> bytes) {
    if (bytes.size() < 12 || std::string_view(bytes.data(), 4) != "RIFF") {
        return core::Status::Error("Invalid RIFF EBX header.");
    }
    const std::string_view form(bytes.data() + 8, 4);
    if (form != std::string_view("EBX\0", 4) && form != "EBXS") {
        return core::Status::Error("Invalid RIFF EBX header.");
    }

    const auto read_size = [bytes](std::size_t offset) {
        std::uint32_t size = 0;
        for (unsigned i = 0; i < 4; ++i) {
            size |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[offset + i])) << (8 * i);
        }
        return size;
    };
    if (read_size(4) != bytes.size() - 8) {
        return core::Status::Error("RIFF EBX size does not match the file.");
    }

    std::vector<EbxChunk> chunks;
    bool has_data = false;
    bool has_fixup = false;
    for (std::size_t offset = 12; offset < bytes.size();) {
        if (bytes.size() - offset < 8) {
            return core::Status::Error("Truncated RIFF EBX chunk header.");
        }
        const std::string_view tag(bytes.data() + offset, 4);
        const auto size = read_size(offset + 4);
        offset += 8;
        const auto remaining = bytes.size() - offset;
        if (size > remaining || (size & 1u) > remaining - size) {
            return core::Status::Error("Truncated RIFF EBX chunk payload or padding.");
        }
        chunks.push_back({std::string(tag), offset, size});
        has_data |= tag == "EBXD" && size != 0;
        has_fixup |= tag == "EFIX" && size != 0;
        offset += size;
        offset += size & 1u;
    }
    if (!has_data || !has_fixup) {
        return core::Status::Error("RIFF EBX requires nonempty EBXD and EFIX chunks.");
    }
    return chunks;
}


namespace {

using Bytes = std::span<const char>;

std::uint64_t read_integer(Bytes bytes, std::size_t offset, std::size_t width) {
    if (offset > bytes.size() || width > bytes.size() - offset) {
        throw std::runtime_error("Truncated EBX property data.");
    }
    std::uint64_t result = 0;
    for (std::size_t i = 0; i < width; ++i) {
        result |= static_cast<std::uint64_t>(static_cast<unsigned char>(bytes[offset + i])) << (8 * i);
    }
    return result;
}

struct Cursor {
    Bytes remaining;

    Bytes take(std::size_t size) {
        if (size > remaining.size()) {
            throw std::runtime_error("Truncated EBX metadata.");
        }
        const auto result = remaining.first(size);
        remaining = remaining.subspan(size);
        return result;
    }

    std::uint32_t u32() { return static_cast<std::uint32_t>(read_integer(take(4), 0, 4)); }

    Bytes table(std::size_t stride) {
        const auto count = u32();
        if (count > remaining.size() / stride) {
            throw std::runtime_error("Invalid EBX metadata table count.");
        }
        return take(count * stride);
    }
};

std::string hex(std::uint64_t value) {
    std::ostringstream out;
    out << "0x" << std::hex << value;
    return out.str();
}

std::string raw(Bytes bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string output = "0x";
    for (const unsigned char byte : bytes) {
        output += digits[byte >> 4];
        output += digits[byte & 15];
    }
    return output;
}

std::string_view terminated(Bytes bytes, std::size_t offset) {
    if (offset >= bytes.size()) {
        throw std::runtime_error("Invalid EBX string offset.");
    }
    const std::string_view tail(bytes.data() + offset, bytes.size() - offset);
    const auto end = tail.find('\0');
    if (end == tail.npos) {
        throw std::runtime_error("Unterminated EBX string.");
    }
    return tail.substr(0, end);
}

struct PropertyReader {
    Bytes data;
    Bytes keys;
    Bytes types;
    Bytes fields;
    Bytes names;
    Bytes strings;
    Bytes imports;
    Bytes guids;
    Bytes signatures;
    bool hashed_names = false;
    std::unordered_map<std::size_t, Bytes> boxed_records;
    std::ostringstream output;
    std::size_t rows_left = 2000;
    std::size_t elements_left = 2000;

    std::string_view name(std::uint32_t reference) const {
        if (!hashed_names) {
            return terminated(strings, reference);
        }
        for (std::size_t i = 0; i < names.size(); i += 8) {
            if (read_integer(names, i, 4) == reference) {
                return terminated(strings, read_integer(names, i + 4, 4));
            }
        }
        return {};
    }

    std::string label(std::uint32_t hash) const {
        const auto text = name(hash);
        return text.empty() ? hex(hash) : std::string(text);
    }

    std::size_t type_size(std::size_t type) const {
        return type < types.size() / 16 ? read_integer(types, type * 16 + 12, 2) : 0;
    }

    std::size_t find_type(std::size_t slot) const {
        const auto type_count = types.size() / 16;
        if (slot >= signatures.size() / 4) {
            return type_count;
        }
        const auto guid = guids.subspan(slot * 16, 16);
        const auto signature = read_integer(signatures, slot * 4, 4);
        for (std::size_t type = 0; type < keys.size() / 20 && type < type_count; ++type) {
            const auto key = keys.subspan(type * 20, 20);
            if (std::ranges::equal(guid, key.first(16)) && signature == read_integer(key, 16, 4)) {
                return type;
            }
        }
        return type_count;
    }

    void line(const std::string& path, const std::string& value) {
        if (rows_left) {
            --rows_left;
            output << path << " = " << value << '\n';
        }
    }

    std::size_t target(std::size_t offset, std::int64_t relative) const {
        if (relative < -static_cast<std::int64_t>(offset) ||
            relative >= static_cast<std::int64_t>(data.size() - offset)) {
            throw std::runtime_error("EBX relative offset is out of bounds.");
        }
        return static_cast<std::size_t>(static_cast<std::int64_t>(offset) + relative);
    }

    void boxed(Bytes storage, const std::string& path, unsigned depth) {
        if (read_integer(storage, 0, 4) == 0) {
            line(path, "null");
            return;
        }
        try {
            if (depth < 16) {
                const auto offset = static_cast<std::size_t>(storage.data() - data.data()) + 8;
                const auto relative = std::bit_cast<std::int64_t>(read_integer(storage, 8, 8));
                const auto start = target(offset, relative);
                const auto record = boxed_records.find(start);
                if (record != boxed_records.end()) {
                    const auto flags = read_integer(record->second, 12, 2);
                    const auto slot = read_integer(record->second, 14, 2);
                    const auto kind = (flags >> 5) & 31;
                    const auto type = kind == 2 ? find_type(slot) : 0;
                    const bool array = ((flags >> 1) & 15) == 4;
                    if (const auto width = value_width(kind, type);
                        width && (array ? 4 : width) <= data.size() - start) {
                        value(kind, type, array, data.subspan(start), path, depth + 1);
                        return;
                    }
                }
            }
        } catch (const std::runtime_error&) {
            // Preserve the original reference when its metadata or payload is invalid.
        }
        line(path, raw(storage));
    }

    void object(std::size_t type, Bytes storage, const std::string& path, unsigned depth) {
        if (depth == 16 || !type_size(type) || type_size(type) > storage.size()) {
            line(path, "[unresolved structure]");
            return;
        }
        const auto first = read_integer(types, type * 16 + 4, 4);
        const auto count = read_integer(types, type * 16 + 8, 2);
        if (first > fields.size() / 12 || count > fields.size() / 12 - first) {
            throw std::runtime_error("Invalid EBX field range.");
        }
        storage = storage.first(type_size(type));
        for (std::size_t i = first; i < first + count && rows_left && elements_left; ++i) {
            --elements_left;
            const auto field = fields.subspan(i * 12, 12);
            const auto offset = read_integer(field, 4, 4);
            const auto flags = read_integer(field, 8, 2);
            const auto class_index = read_integer(field, 10, 2);
            const auto kind = (flags >> 5) & 31;
            if (kind == 0 && offset == 0) {
                object(class_index, storage, path, depth + 1);
                continue;
            }
            const auto property = path + "." + label(static_cast<std::uint32_t>(read_integer(field, 0, 4)));
            if (offset >= storage.size()) {
                line(property, "[field offset out of bounds]");
                continue;
            }
            try {
                value(kind, class_index, ((flags >> 1) & 15) == 4, storage.subspan(offset), property, depth);
            } catch (const std::runtime_error&) {
                line(property, "[invalid value]");
            }
        }
    }

    std::size_t value_width(std::size_t kind, std::size_t type) const {
        constexpr std::size_t widths[]{0, 0, 0, 8, 0, 0, 32, 8, 4, 8, 1, 1, 1, 2, 2,
                                       4, 4, 8, 8, 4, 8, 16, 20, 8, 0, 8, 16};
        return kind == 2 ? type_size(type) : kind < std::size(widths) ? widths[kind] : 0;
    }

    void value(std::size_t kind, std::size_t type, bool array, Bytes storage,
               const std::string& path, unsigned depth) {
        const auto width = value_width(kind, type);
        const auto offset = static_cast<std::size_t>(storage.data() - data.data());
        if (array) {
            const auto relative = std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(read_integer(storage, 0, 4)));
            const auto start = target(offset, relative);
            if (start < 4) {
                throw std::runtime_error("Invalid EBX array offset.");
            }
            const auto count = read_integer(data, start - 4, 4);
            if (width && count > (data.size() - start) / width) {
                throw std::runtime_error("Truncated EBX array.");
            }
            line(path, "[" + std::to_string(count) + "]");
            for (std::size_t i = 0; width && i < count && rows_left && elements_left; ++i) {
                --elements_left;
                value(kind, type, false, data.subspan(start + i * width, width),
                      path + "[" + std::to_string(i) + "]", depth);
            }
            return;
        }
        if (kind == 2 && width) {
            object(type, storage, path, depth + 1);
            return;
        }
        if (!width || width > storage.size()) {
            line(path, "[unresolved value, type " + std::to_string(kind) + "]");
            return;
        }
        storage = storage.first(width);
        if (kind == 7 || kind == 9) {
            const auto relative = std::bit_cast<std::int64_t>(read_integer(storage, 0, 8));
            const auto string = relative == -1 ? std::string_view{} : terminated(data, target(offset, relative));
            std::ostringstream quoted;
            quoted << std::quoted(std::string(string.substr(0, 512)));
            line(path, quoted.str() + (string.size() > 512 ? " …" : ""));
            return;
        }
        if (kind == 3) {
            const auto reference = static_cast<std::uint32_t>(read_integer(storage, 0, 4));
            if (reference == 0) {
                line(path, "null");
            } else if (reference & 1) {
                const auto index = (reference >> 1);
                if (index >= imports.size() / 32) {
                    throw std::runtime_error("Invalid EBX import index.");
                }
                line(path, "import " + raw(imports.subspan(index * 32, 32)));
            } else {
                line(path, "instance at " + hex(target(offset, std::bit_cast<std::int32_t>(reference))));
            }
            return;
        }
        if (kind == 26) {
            boxed(storage, path, depth);
            return;
        }
        if (kind == 6 || kind >= 21) {
            line(path, raw(storage));
            return;
        }
        const auto number = read_integer(storage, 0, width);
        switch (kind) {
        case 8:
        case 15: line(path, std::to_string(std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(number)))); break;
        case 10: line(path, number ? "true" : "false"); break;
        case 11: line(path, std::to_string(std::bit_cast<std::int8_t>(static_cast<std::uint8_t>(number)))); break;
        case 13: line(path, std::to_string(std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(number)))); break;
        case 17: line(path, std::to_string(std::bit_cast<std::int64_t>(number))); break;
        case 19: line(path, std::to_string(std::bit_cast<float>(static_cast<std::uint32_t>(number)))); break;
        case 20: line(path, std::to_string(std::bit_cast<double>(number))); break;
        default: line(path, std::to_string(number)); break;
        }
    }
};

struct EbxMetadata {
    Bytes partition;
    Bytes instances;
    std::uint32_t exported;
};

Cursor fixup_cursor(Bytes bytes, const std::vector<EbxChunk>& chunks) {
    // inspect_ebx requires EFIX before either document reader reaches this point.
    const auto fixup = std::ranges::find(chunks, "EFIX", &EbxChunk::tag);
    return {bytes.subspan(fixup->offset, fixup->size)};
}

std::span<const char, 16> read_partition_guid(Cursor& fixup) {
    return fixup.take(16).first<16>();
}

EbxMetadata read_metadata(Bytes bytes, const std::vector<EbxChunk>& chunks, PropertyReader& reader,
                          bool read_boxed = false) {
    Bytes data, reflection, extras;
    bool has_names = false;
    for (const auto& chunk : chunks) {
        if (chunk.tag == "EBXD") {
            const auto padding = (16 - chunk.offset % 16) % 16;
            if (padding > chunk.size) {
                throw std::runtime_error("Truncated aligned EBX data.");
            }
            data = bytes.subspan(chunk.offset + padding, chunk.size - padding);
        } else if (chunk.tag == "EBXX") {
            extras = bytes.subspan(chunk.offset, chunk.size);
        } else if (chunk.tag == "RFL2" || (chunk.tag == "REFL" && !has_names)) {
            reflection = bytes.subspan(chunk.offset, chunk.size);
            has_names = chunk.tag == "RFL2";
        }
    }
    if (reflection.empty()) {
        throw std::runtime_error("This EBX has no embedded reflection metadata.");
    }
    auto fixup = fixup_cursor(bytes, chunks);
    const auto partition = read_partition_guid(fixup);
    const auto guids = fixup.table(16);
    const auto signatures = fixup.table(4);
    const auto exported = fixup.u32();
    const auto instances = fixup.table(4);
    fixup.table(4); // Pointer offsets
    fixup.table(4); // Resource reference offsets
    const auto imports = fixup.table(32);
    // Some EFIX tables end with GUID-only slots. Only the signed prefix
    // can be matched to embedded reflection keys.
    if (signatures.size() / 4 > guids.size() / 16 || exported > instances.size() / 4) {
        throw std::runtime_error("Invalid EBX instance metadata.");
    }

    Cursor schema{reflection};
    reader.data = data;
    reader.keys = schema.table(20);
    reader.types = schema.table(16);
    reader.fields = schema.table(12);
    reader.imports = imports;
    reader.guids = guids;
    reader.signatures = signatures;
    schema.table(12);
    schema.table(8);
    reader.hashed_names = has_names;
    if (has_names) {
        reader.names = schema.table(8);
    }
    reader.strings = schema.remaining;
    if (read_boxed && !extras.empty()) {
        try {
            Cursor extra{extras};
            const auto array_count = extra.u32();
            const auto boxed_count = extra.u32();
            constexpr std::size_t record_size = 16;
            if (array_count <= extra.remaining.size() / record_size) {
                extra.take(array_count * record_size);
                if (boxed_count <= extra.remaining.size() / record_size) {
                    for (std::size_t i = 0; i < boxed_count; ++i) {
                        const auto record = extra.take(record_size);
                        const auto offset = read_integer(record, 0, 4);
                        if (offset < data.size()) {
                            reader.boxed_records.try_emplace(offset, record);
                        }
                    }
                }
            }
        } catch (const std::runtime_error&) {
            // Missing or malformed optional records leave boxed references available as raw bytes.
        }
    }
    return {partition, instances, exported};
}

struct EbxInstance {
    std::size_t offset;
    std::size_t type;
    Bytes class_guid;
    Bytes exported_guid;
};

std::optional<EbxInstance> resolve_instance(const EbxMetadata& metadata, const PropertyReader& reader,
                                            std::size_t index) {
    const auto offset = read_integer(metadata.instances, index * 4, 4);
    const auto slot = read_integer(reader.data, offset, 4);
    const bool exported = index < metadata.exported;
    if (slot >= reader.signatures.size() / 4 || (exported && offset < 16)) {
        return std::nullopt;
    }
    return EbxInstance{offset, reader.find_type(slot), reader.guids.subspan(slot * 16, 16),
                       exported ? reader.data.subspan(offset - 16, 16) : Bytes{}};
}

}  // namespace

core::Result<std::span<const char, 16>> read_ebx_partition_guid(std::span<const char> bytes) {
    const auto chunks = inspect_ebx(bytes);
    if (!chunks) {
        return chunks.status();
    }
    try {
        auto fixup = fixup_cursor(bytes, chunks.value());
        return read_partition_guid(fixup);
    } catch (const std::runtime_error&) {
        return core::Status::Error("The replacement EBX is missing its partition GUID.");
    }
}

std::string read_ebx_root_type(std::span<const char> bytes) {
    const auto chunks = inspect_ebx(bytes);
    if (!chunks) {
        return {};
    }
    try {
        PropertyReader reader;
        const auto metadata = read_metadata(bytes, chunks.value(), reader);
        if (metadata.instances.empty()) {
            return {};
        }
        const auto root = resolve_instance(metadata, reader, 0);
        if (!root || root->type == reader.types.size() / 16) {
            return {};
        }
        return std::string(reader.name(static_cast<std::uint32_t>(read_integer(reader.types, root->type * 16, 4))));
    } catch (const std::runtime_error&) {
        return {};
    }
}

core::Result<std::vector<io::Guid>> read_ebx_audio_chunks(std::span<const char> bytes) {
    const auto chunks = inspect_ebx(bytes);
    if (!chunks) {
        return chunks.status();
    }
    try {
        PropertyReader reader;
        const auto metadata = read_metadata(bytes, chunks.value(), reader);
        const auto root = resolve_instance(metadata, reader, 0);
        if (!root || root->type >= reader.types.size() / 16) {
            return core::Status::Error("Audio requires a reflected wave asset.");
        }
        const auto name = reader.name(static_cast<std::uint32_t>(read_integer(reader.types, root->type * 16, 4)));
        if (name != "NewWaveAsset" && name != "LocalizedWaveAsset") {
            return core::Status::Error("Select a NewWave or LocalizedWave asset.");
        }
        for (auto type = root->type, depth = std::size_t{0};
             depth < 16 && type < reader.types.size() / 16; ++depth) {
            const auto first = read_integer(reader.types, type * 16 + 4, 4);
            const auto count = read_integer(reader.types, type * 16 + 8, 2);
            type = reader.types.size() / 16;
            for (std::size_t i = first; i < first + count; ++i) {
                const auto offset = read_integer(reader.fields, i * 12 + 4, 4);
                const auto flags = read_integer(reader.fields, i * 12 + 8, 2);
                const auto field_type = read_integer(reader.fields, i * 12 + 10, 2);
                if ((flags >> 5 & 31) == 0 && offset == 0) {
                    type = field_type;
                }
                if ((flags >> 5 & 31) != 2 || (flags >> 1 & 15) != 4 ||
                    reader.name(static_cast<std::uint32_t>(read_integer(reader.fields, i * 12, 4))) != "Chunks") {
                    continue;
                }
                const auto stride = reader.type_size(field_type);
                const auto start = root->offset + offset;
                const auto relative = std::bit_cast<std::int32_t>(
                    static_cast<std::uint32_t>(read_integer(reader.data, start, 4)));
                const auto entries = reader.target(start, relative);
                if (!stride || entries < 4) {
                    break;
                }
                const auto size = read_integer(reader.data, entries - 4, 4);
                if (size > (reader.data.size() - entries) / stride) {
                    break;
                }
                const auto chunk_first = read_integer(reader.types, field_type * 16 + 4, 4);
                const auto chunk_count = read_integer(reader.types, field_type * 16 + 8, 2);
                for (std::size_t field = chunk_first; field < chunk_first + chunk_count; ++field) {
                    if (reader.name(static_cast<std::uint32_t>(read_integer(reader.fields, field * 12, 4))) != "ChunkId") {
                        continue;
                    }
                    const auto guid_offset = read_integer(reader.fields, field * 12 + 4, 4);
                    if (guid_offset > stride || stride - guid_offset < 16) {
                        break;
                    }
                    std::vector<io::Guid> guids;
                    guids.reserve(size);
                    for (std::size_t index = 0; index < size; ++index) {
                        io::Guid guid;
                        std::ranges::copy(reader.data.subspan(entries + index * stride + guid_offset, 16),
                                          guid.bytes.begin());
                        guids.push_back(guid);
                    }
                    return guids;
                }
            }
        }
    } catch (const std::runtime_error&) {
        return core::Status::Error("Invalid wave asset chunk metadata.");
    }
    return core::Status::Error("No reflected audio chunks found.");
}

namespace {

std::optional<std::uint64_t> read_root_resource(
    std::span<const char> bytes, std::string_view asset_kind, std::string_view field_name) {
    const auto chunks = inspect_ebx(bytes);
    if (!chunks) {
        return std::nullopt;
    }
    try {
        PropertyReader reader;
        const auto metadata = read_metadata(bytes, chunks.value(), reader);
        if (metadata.instances.empty()) {
            return std::nullopt;
        }
        const auto root = resolve_instance(metadata, reader, 0);
        if (!root || root->type >= reader.types.size() / 16) {
            return std::nullopt;
        }
        const auto name = reader.name(static_cast<std::uint32_t>(read_integer(reader.types, root->type * 16, 4)));
        if (name.find(asset_kind) == std::string_view::npos || !name.ends_with("Asset")) {
            return std::nullopt;
        }
        auto type = root->type;
        const auto storage = reader.data.subspan(root->offset);
        for (int depth = 0; depth < 16 && type < reader.types.size() / 16; ++depth) {
            const auto first = read_integer(reader.types, type * 16 + 4, 4);
            const auto count = read_integer(reader.types, type * 16 + 8, 2);
            type = reader.types.size() / 16;
            for (std::size_t i = first; i < first + count; ++i) {
                const auto kind = (read_integer(reader.fields, i * 12 + 8, 2) >> 5) & 31;
                const auto offset = read_integer(reader.fields, i * 12 + 4, 4);
                if (kind == 0 && offset == 0) {
                    type = read_integer(reader.fields, i * 12 + 10, 2);
                }
                if (kind == 23 && ((read_integer(reader.fields, i * 12 + 8, 2) >> 1) & 15) != 4 &&
                    reader.name(static_cast<std::uint32_t>(read_integer(reader.fields, i * 12, 4))) == field_name) {
                    const auto rid = read_integer(storage, offset, 8);
                    return rid ? std::optional{rid} : std::nullopt;
                }
            }
        }
    } catch (const std::runtime_error&) {
        // Missing reflection or a malformed field leaves Details and Bytes available.
    }
    return std::nullopt;
}

}  // namespace

std::optional<std::uint64_t> read_ebx_texture_resource(std::span<const char> bytes) {
    return read_root_resource(bytes, "Texture", "Resource");
}

std::optional<std::uint64_t> read_ebx_mesh_resource(std::span<const char> bytes) {
    return read_root_resource(bytes, "Mesh", "MeshSetResource");
}

core::Result<std::string> describe_ebx_properties(std::span<const char> bytes) {
    const auto chunks = inspect_ebx(bytes);
    if (!chunks) {
        return chunks.status();
    }
    try {
        PropertyReader reader;
        const auto metadata = read_metadata(bytes, chunks.value(), reader, true);
        reader.output << "Partition " << raw(metadata.partition) << '\n';
        for (std::size_t i = 0; i < metadata.instances.size() / 4 && reader.rows_left; ++i) {
            const auto instance = resolve_instance(metadata, reader, i);
            const auto prefix = "Instance " + std::to_string(i);
            if (!instance) {
                reader.line(prefix, "[invalid instance metadata]");
                continue;
            }
            const auto type = instance->type;
            if (type == reader.types.size() / 16) {
                reader.line(prefix, "[missing type descriptor " + raw(instance->class_guid) + "]");
                continue;
            }
            reader.output << '\n';
            reader.line(prefix, reader.label(static_cast<std::uint32_t>(read_integer(reader.types, type * 16, 4))) +
                (instance->exported_guid.empty() ? "" : " (exported " + raw(instance->exported_guid) + ")"));
            reader.object(type, reader.data.subspan(instance->offset), prefix, 0);
        }
        if (!reader.rows_left || !reader.elements_left) {
            reader.output << "\nAdditional properties omitted.\n";
        }
        return reader.output.str();
    } catch (const std::runtime_error& error) {
        return core::Status::Error(error.what());
    }
}

}  // namespace reskate::sdk
