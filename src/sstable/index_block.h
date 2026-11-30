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
#include "file/file_meta.h"
#include "util/aligned_buffer.h"
#include "util/coding.h"
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

// Default index-block segment size; the writer accepts a per-instance size.
inline constexpr size_t kDefaultBlockSize = 4096; // 4KB

// Segment sizes are rounded up to this multiple (uncompressed size only; stored
// blocks may be compressed and unaligned).
inline constexpr size_t kIndexBlockAlignment = kDirectIOAlignment; // 4096

// Segment size bounds.  The 64KB ceiling follows from the 16-bit
// key_local_offset that must address the whole segment.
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
inline constexpr size_t kIndexHeaderSize = 8;
inline constexpr size_t kIndexSlotSize = 15;

// Field offsets within one forward slot.
inline constexpr size_t kSlotKeyOffsetOff = 0;         // key_local_offset (2B)
inline constexpr size_t kSlotTypeOff = 2;              // type (1B)
inline constexpr size_t kSlotFileOrBlockOffsetOff = 3; // file_id / block_offset (4B)
inline constexpr size_t kSlotSizeOff = 7;              // size (4B)
inline constexpr size_t kSlotDataOffsetOff = 11;       // data_offset (4B)

struct ValueHandle {
    EntryType type;
    // Blob: vLog file id.  Inline/tombstone: absolute data-block offset in
    // -Data.adb.
    uint32_t file_id;
    // Blob: absolute offset of the complete vLog record.  Inline/tombstone:
    // offset of the record inside the uncompressed data block.
    uint32_t data_offset;
    // Inline/tombstone: on-disk size of the data block.  Blob: full encoded
    // record size.
    uint32_t size;
};

// Serializes an index block into a fixed-size segment; see SSTABLE_FORMAT.md
// section 2 for the layout.
class IndexBlockBuilder {
  public:
    // `block_size` is clamped and aligned via round_index_block_size().
    // `max_key_size` is capped to block_size() / 4; longer keys are rejected by
    // add().
    explicit IndexBlockBuilder(size_t block_size = kDefaultBlockSize, size_t max_key_size = kDefaultMaxKeySize)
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

    // Retargets the writer for the next block.  Fails (returning false) while
    // the current block has un-emitted entries; on success the block state is
    // cleared.
    bool set_block_size(size_t block_size);

    // Appends one entry.  False means the block is full/sealed or the key is too
    // large; the caller must then emit this block and start a new one.
    bool add(std::string_view key, ValueHandle handle, uint64_t timestamp);

    bool sealed() const noexcept { return sealed_; }
    bool finished() const noexcept { return finished_; }

    // Seals the block, writes the header and returns the full segment.
    // Idempotent.
    std::string_view finish() noexcept {
        write_header();
        sealed_ = true;
        finished_ = true;
        return std::string_view(buffer_, block_size_);
    }

    // Configured (and aligned) segment size in bytes.
    size_t block_size() const noexcept { return block_size_; }

    // Effective key limit: the requested max_key_size capped to block_size() / 4.
    size_t max_key_size() const noexcept {
        const size_t cap = block_size_ / 4;
        return requested_max_key_size_ < cap ? requested_max_key_size_ : cap;
    }

    bool empty() const noexcept { return slot_count_ == 0; }

    // Greatest key stored in this block, or empty if none.  The view points into
    // this writer's buffer and is valid until reset()/destruction.
    std::string_view last_key() const noexcept {
        if (last_entry_offset_ < 0) { return std::string_view(); }
        const char *entry = buffer_ + last_entry_offset_;
        const uint16_t key_len = decode_fixed_16(entry);
        return std::string_view(entry + sizeof(uint16_t), key_len);
    }

    // Byte offset of the last stored entry within the segment, or -1 if empty.
    int64_t last_entry_offset() const noexcept { return last_entry_offset_; }

  private:
    // Encodes the header.  Only valid once slot_count_ is final.
    void write_header() noexcept;

    size_t block_size_;
    size_t requested_max_key_size_;
    char *buffer_;
    uint32_t slot_count_{0};
    size_t free_space_boundary_;
    int64_t last_entry_offset_{-1};
    bool sealed_{false};
    bool finished_{false};
};

// Size of the iterator value() record (see SSTABLE_FORMAT.md section 2); decode
// it with IndexBlockReader::decode_value().
inline constexpr size_t kIndexValueSize =
    sizeof(uint8_t) + sizeof(uint32_t) + sizeof(uint32_t) + sizeof(uint32_t) + sizeof(uint64_t);

// A fully decoded index block entry.
struct IndexBlockEntry {
    std::string_view key;
    ValueHandle handle;
    uint64_t timestamp;
};

// Parses an index block segment produced by IndexBlockBuilder.  Views point into
// the block buffer, which must outlive the reader.
//
// `block_size` is clamped and aligned like the writer's (see
// round_index_block_size); only the first `block_size` bytes are parsed.
// valid() is false for a truncated or malformed block.
class IndexBlockReader {
  public:
    explicit IndexBlockReader(std::string_view block, size_t block_size = kDefaultBlockSize);

    IndexBlockReader(const IndexBlockReader &) = delete;
    IndexBlockReader &operator=(const IndexBlockReader &) = delete;

    bool valid() const { return valid_; }

    // Configured (and aligned) segment size this block was read with.
    size_t block_size() const { return block_size_; }

    // Number of entries (slots) in the block.
    size_t size() const { return slot_count_; }
    bool empty() const { return slot_count_ == 0; }

    // Index of the first entry whose key is >= `target` under `cmp`, or size()
    // when every key is smaller.
    size_t lower_bound(std::string_view target, const Comparator &cmp) const;

    // Decoded entry at index (0 <= index < size()); slots are in ascending key
    // order.
    IndexBlockEntry entry(size_t index) const;
    std::string_view key(size_t index) const { return entry(index).key; }
    ValueHandle handle(size_t index) const { return entry(index).handle; }
    uint64_t timestamp(size_t index) const { return entry(index).timestamp; }

    // Returns a heap-allocated iterator over the entries in ascending key order
    // (caller deletes); value() is a kIndexValueSize-byte record.  This reader
    // and its buffer must outlive the iterator.
    Iterator *new_iterator(Comparator comparator = Comparator{}) const;

    // Decodes an iterator value() view.  Returns false unless it is exactly
    // kIndexValueSize bytes.
    static bool decode_value(std::string_view value, ValueHandle *handle, uint64_t *timestamp);

  private:
    const char *data_;
    size_t size_;
    size_t block_size_;
    uint32_t slot_count_;
    bool valid_;
};

} // namespace ANCHORDB_NAMESPACE
