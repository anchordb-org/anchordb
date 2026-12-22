// Copyright 2026 Tassok Imam Wasi

// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at

//     http://www.apache.org/licenses/LICENSE-2.0

// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#pragma once

#include "anchordb/anchordb_namespace.h"
#include "anchordb/compressor.h"
#include "anchordb/status.h"
#include "db/db_format.h"
#include "util/coding.h"
#include "util/crc32.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace ANCHORDB_NAMESPACE {

// `crc32`, `timestamp`, `EntryType`, `Compressor::id`
inline constexpr size_t kVlogEntryHeaderSize =
    sizeof(uint32_t) + sizeof(uint64_t) + sizeof(uint8_t) + sizeof(uint32_t); // 17B
inline constexpr size_t kVlogEntryKeySizeSize = sizeof(uint16_t);             // 2B
inline constexpr size_t kVlogEntryValueSizeSize = sizeof(uint32_t);           // 4B
inline constexpr size_t kVlogEntryMinSize = kVlogEntryHeaderSize + kVlogEntryKeySizeSize + kVlogEntryValueSizeSize;
inline constexpr size_t kVlogTombstoneMinSize = kVlogEntryHeaderSize + kVlogEntryKeySizeSize;

struct ParsedVlogEntry {
    uint64_t timestamp = 0;
    std::string key;
    std::string value;
    EntryType type = EntryType::Inline;

    ParsedVlogEntry() = default;

    ParsedVlogEntry(std::string_view key, std::string_view value, EntryType type, uint64_t timestamp)
        : timestamp(timestamp), key(key), value(value), type(type) {}
};

inline Status encode_vlog(std::string_view key, std::string_view value_bytes, EntryType type,
                          const Compressor &compressor, uint64_t timestamp, std::string *dst,
                          int compression_level = 1) {
    if (dst == nullptr) { return Status::invalid_argument("encode_vlog: null destination"); }
    if (!is_valid_entry_type(type)) { return Status::invalid_argument("encode_vlog: invalid entry type"); }
    if (key.size() > UINT16_MAX) {
        return Status::invalid_argument("encode_vlog: key too large", std::to_string(key.size()));
    }
    if (type != EntryType::Tombstone && value_bytes.size() > UINT32_MAX) {
        return Status::invalid_argument("encode_vlog: value too large", std::to_string(value_bytes.size()));
    }

    std::string compressed;
    std::string_view stored_value;
    uint32_t compressor_id = 0;
    if (type != EntryType::Tombstone) {
        stored_value = value_bytes;
        if (compressor.id != 0 && compressor.compress != nullptr && !value_bytes.empty()) {
            int level = compression_level;
            if (!compressor.compress(value_bytes.data(), value_bytes.size(), &compressed, &level)) {
                return Status::io_error("encode_vlog: value compression failed");
            }
            if (compressed.size() < value_bytes.size()) {
                if (compressed.size() > UINT32_MAX) {
                    return Status::invalid_argument("encode_vlog: compressed value too large",
                                                    std::to_string(compressed.size()));
                }
                stored_value = compressed;
                compressor_id = compressor.id;
            }
        }
    }

    const size_t start = dst->size();
    size_t record_size = kVlogEntryHeaderSize + kVlogEntryKeySizeSize + key.size();
    if (type != EntryType::Tombstone) { record_size += kVlogEntryValueSizeSize + stored_value.size(); }
    dst->reserve(start + record_size);

    put_fixed_32(dst, 0);
    put_fixed_64(dst, timestamp);
    dst->push_back(static_cast<char>(static_cast<uint8_t>(type)));
    put_fixed_32(dst, compressor_id);
    put_fixed_16(dst, static_cast<uint16_t>(key.size()));
    dst->append(key.data(), key.size());
    if (type != EntryType::Tombstone) {
        put_fixed_32(dst, static_cast<uint32_t>(stored_value.size()));
        dst->append(stored_value.data(), stored_value.size());
    }

    const char *covered = dst->data() + start + sizeof(uint32_t);
    const size_t covered_size = dst->size() - start - sizeof(uint32_t);
    const uint32_t crc = mask(value(covered, covered_size));
    encode_fixed_32(&(*dst)[start], crc);
    return Status::ok();
}

inline Status parse_vlog(std::string_view src, const Compressor &compressor, ParsedVlogEntry *entry) {
    if (entry == nullptr) { return Status::invalid_argument("parse_vlog: null output"); }
    if (src.size() < kVlogTombstoneMinSize) {
        return Status::corruption("parse_vlog: vlog entry truncated: shorter than header", std::to_string(src.size()));
    }

    const char *ptr = src.data();
    const uint32_t stored_crc = decode_fixed_32(ptr);
    const uint64_t timestamp = decode_fixed_64(ptr);
    const uint8_t type_byte = static_cast<uint8_t>(ptr[0]);
    const EntryType type = static_cast<EntryType>(type_byte);
    if (!is_valid_entry_type(type)) {
        return Status::corruption("parse_vlog: vlog entry invalid entry type", std::to_string(type_byte));
    }
    ptr += sizeof(uint8_t);
    const uint32_t compressor_id = decode_fixed_32(ptr);
    const uint16_t key_size = decode_fixed_16(ptr);

    size_t offset = kVlogEntryHeaderSize + kVlogEntryKeySizeSize;
    if (src.size() - offset < static_cast<size_t>(key_size)) {
        return Status::corruption("parse_vlog: vlog entry truncated key");
    }
    const std::string_view key = src.substr(offset, key_size);
    offset += key_size;
    ptr += key_size;

    std::string_view stored_value;
    if (type == EntryType::Tombstone) {
        if (offset != src.size()) {
            return Status::corruption("parse_vlog: vlog entry has trailing bytes", std::to_string(src.size() - offset));
        }
    } else {
        if (src.size() - offset < kVlogEntryValueSizeSize) {
            return Status::corruption("parse_vlog: vlog entry truncated value");
        }
        const uint32_t value_size = decode_fixed_32(ptr);
        offset += kVlogEntryValueSizeSize;
        if (src.size() - offset < static_cast<size_t>(value_size)) {
            return Status::corruption("parse_vlog: vlog entry truncated value");
        }
        stored_value = src.substr(offset, value_size);
        offset += value_size;
        if (offset != src.size()) {
            return Status::corruption("parse_vlog: vlog entry has trailing bytes", std::to_string(src.size() - offset));
        }
    }

    const uint32_t computed_crc = mask(value(src.data() + sizeof(uint32_t), src.size() - sizeof(uint32_t)));
    if (stored_crc != computed_crc) { return Status::corruption("parse_vlog: vlog entry crc mismatch"); }

    ParsedVlogEntry parsed;
    parsed.timestamp = timestamp;
    parsed.type = type;
    parsed.key.assign(key.data(), key.size());

    if (type != EntryType::Tombstone) {
        if (compressor_id == 0) {
            parsed.value.assign(stored_value.data(), stored_value.size());
        } else {
            Compressor resolved;
            const Compressor *codec = &compressor;
            if (compressor.id != compressor_id) {
                resolved = new_compressor_by_id(compressor_id);
                codec = &resolved;
            }
            if (codec->id != compressor_id || codec->uncompress == nullptr ||
                codec->get_uncompressed_length == nullptr) {
                return Status::corruption("parse_vlog: vlog entry unsupported compression codec",
                                          std::to_string(compressor_id));
            }

            size_t uncompressed_size = 0;
            if (!codec->get_uncompressed_length(stored_value.data(), stored_value.size(), &uncompressed_size)) {
                return Status::corruption("parse_vlog: vlog entry invalid compressed value");
            }
            if (uncompressed_size > UINT32_MAX) {
                return Status::corruption("parse_vlog: vlog entry decompressed value too large",
                                          std::to_string(uncompressed_size));
            }

            parsed.value.resize(uncompressed_size);
            if (uncompressed_size != 0 &&
                !codec->uncompress(stored_value.data(), stored_value.size(), parsed.value.data())) {
                return Status::corruption("parse_vlog: vlog entry decompression failed");
            }
        }
    }

    *entry = std::move(parsed);
    return Status::ok();
}

} // namespace ANCHORDB_NAMESPACE
