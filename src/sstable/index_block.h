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
#include "anchordb/comparator.h"
#include "anchordb/iterator.h"
#include "db/db_format.h"
#include "file/util.h"
#include "util/aligned_buffer.h"
#include "util/coding.h"
#include "util/crc32.h"
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <sys/types.h>

namespace ANCHORDB_NAMESPACE {

inline constexpr size_t kDefaultIndexBlockSize = 4096;             // 4KB
inline constexpr size_t kIndexBlockAlignment = kDirectIoAlignment; // 4KB
inline constexpr size_t kMinIndexBlockSize = kIndexBlockAlignment; // 4KB
inline constexpr size_t kMaxIndexBlockSize = 64 * 1024;            // 64KB

// Clamps `block_size` to [kMinIndexBlockSize, kMaxIndexBlockSize] and rounds it
// up to a kIndexBlockAlignment multiple.  Shared by the writer and reader.
inline size_t round_index_block_size(size_t block_size) noexcept {
    if (block_size < kMinIndexBlockSize) { block_size = kMinIndexBlockSize; }
    if (block_size > kMaxIndexBlockSize) { block_size = kMaxIndexBlockSize; }
    const size_t aligned = round_up(block_size, kIndexBlockAlignment);
    return aligned > kMaxIndexBlockSize ? kMaxIndexBlockSize : aligned;
}

// Fixed on-disk sizes of the index block layout.
inline constexpr size_t kIndexBlockHeaderSize = 12;
inline constexpr size_t kIndexSlotSize = 15;

struct IndexValueHandle {
  public:
    constexpr IndexValueHandle() noexcept = default;

    static constexpr IndexValueHandle make(EntryType type, uint32_t lane_a, uint32_t lane_b,
                                           uint32_t record_offset) noexcept {
        return IndexValueHandle{type, lane_a, lane_b, record_offset};
    }

    static constexpr IndexValueHandle make_inline(uint32_t block_offset, uint32_t block_size,
                                                  uint32_t record_offset) noexcept {
        return make(EntryType::Inline, block_offset, block_size, record_offset);
    }

    static constexpr IndexValueHandle make_blob(uint32_t file_id, uint32_t record_size,
                                                uint32_t record_offset) noexcept {
        return make(EntryType::Blob, file_id, record_size, record_offset);
    }

    static constexpr IndexValueHandle make_tombstone() noexcept { return make(EntryType::Tombstone, 0, 0, 0); }

    constexpr EntryType type() const noexcept { return type_; }
    constexpr uint32_t block_offset() const noexcept { return lane_a_; }
    constexpr uint32_t block_size() const noexcept { return lane_b_; }
    constexpr uint32_t file_id() const noexcept { return lane_a_; }
    constexpr uint32_t record_size() const noexcept { return lane_b_; }
    constexpr uint32_t record_offset() const noexcept { return record_offset_; }

  private:
    constexpr IndexValueHandle(EntryType type, uint32_t lane_a, uint32_t lane_b, uint32_t record_offset) noexcept
        : type_(type), lane_a_(lane_a), lane_b_(lane_b), record_offset_(record_offset) {}

    EntryType type_ = EntryType::Inline;
    uint32_t lane_a_ = 0;
    uint32_t lane_b_ = 0;
    uint32_t record_offset_ = 0;
};

class IndexBlockBuilder {
  public:
    explicit IndexBlockBuilder(size_t block_size = kDefaultIndexBlockSize, size_t max_key_size = kDefaultMaxKeySize)
        : block_size_(round_index_block_size(block_size)), requested_max_key_size_(max_key_size),
          buffer_(new char[block_size_]), free_space_boundary_(block_size_) {}

    IndexBlockBuilder(const IndexBlockBuilder &) = delete;
    IndexBlockBuilder &operator=(const IndexBlockBuilder &) = delete;

    ~IndexBlockBuilder() { delete[] buffer_; }

    void reset() noexcept {
        slot_count_ = 0;
        free_space_boundary_ = block_size_;
        last_entry_offset_ = -1;
        sealed_ = false;
        finished_ = false;
    }

    bool set_block_size(size_t block_size);
    bool add(std::string_view key, IndexValueHandle handle, uint64_t timestamp);

    bool sealed() const noexcept { return sealed_; }
    bool finished() const noexcept { return finished_; }

    std::string_view finish() noexcept {
        write_header();
        sealed_ = true;
        finished_ = true;
        return std::string_view(buffer_, block_size_);
    }

    size_t block_size() const noexcept { return block_size_; }
    size_t max_key_size() const noexcept {
        const size_t cap = block_size_ / 4;
        return requested_max_key_size_ < cap ? requested_max_key_size_ : cap;
    }

    bool empty() const noexcept { return slot_count_ == 0; }

    std::string_view last_key() const noexcept {
        if (last_entry_offset_ < 0) { return std::string_view(); }
        const char *entry = buffer_ + last_entry_offset_;
        const uint16_t key_len = decode_fixed_16(entry);
        return std::string_view(entry + sizeof(uint16_t), key_len);
    }

    uint32_t last_entry_offset() const noexcept { return last_entry_offset_; }

  private:
    void write_header() noexcept {
        encode_fixed_32(buffer_ + sizeof(uint32_t), slot_count_);
        encode_fixed_32(buffer_ + 2 * sizeof(uint32_t), static_cast<uint32_t>(free_space_boundary_));
        uint32_t crc = mask(value(buffer_ + sizeof(uint32_t), block_size_));
        encode_fixed_32(buffer_, crc);
    }

    size_t block_size_;
    size_t requested_max_key_size_;
    char *buffer_;
    uint32_t slot_count_{0};
    size_t free_space_boundary_;
    int last_entry_offset_{-1};
    bool sealed_{false};
    bool finished_{false};
};

// Size of the iterator value() record (see SSTABLE_FORMAT.md)
inline constexpr size_t kIndexValueSize =
    sizeof(uint8_t) + sizeof(uint32_t) + sizeof(uint32_t) + sizeof(uint32_t) + sizeof(uint64_t);

struct IndexBlockEntry {
    std::string_view key;
    IndexValueHandle handle;
    uint64_t timestamp;
};

class IndexBlockReader {
  public:
    explicit IndexBlockReader(std::string_view block, size_t block_size = kDefaultIndexBlockSize);

    IndexBlockReader(const IndexBlockReader &) = delete;
    IndexBlockReader &operator=(const IndexBlockReader &) = delete;

    bool valid() const { return valid_; }
    size_t block_size() const { return block_size_; }
    size_t size() const { return slot_count_; }
    bool empty() const { return slot_count_ == 0; }

    // Index of the first entry whose key is >= `target` under `cmp`, or size()
    // when every key is smaller.
    size_t lower_bound(std::string_view target, const Comparator &cmp) const;

    IndexBlockEntry entry(size_t index) const;
    std::string_view key(size_t index) const { return entry(index).key; }
    IndexValueHandle handle(size_t index) const { return entry(index).handle; }
    uint64_t timestamp(size_t index) const { return entry(index).timestamp; }

    Iterator *new_iterator(Comparator comparator = Comparator{}) const;

    // Decodes an iterator value() view.  Returns false unless it is exactly
    // kIndexValueSize bytes.
    static bool decode_value(std::string_view value, IndexValueHandle *handle, uint64_t *timestamp);

  private:
    const char *data_;
    size_t size_;
    size_t block_size_;
    uint32_t slot_count_;
    bool valid_;
};

} // namespace ANCHORDB_NAMESPACE
