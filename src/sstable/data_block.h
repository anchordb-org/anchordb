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
#include "util/coding.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ANCHORDB_NAMESPACE {

// Default target size of one uncompressed -Data.adb block.  Blocks hold whole
// records only and may exceed the target by one record.
inline constexpr size_t kDefaultDataBlockSize = 32 * 1024; // 32KB

// Hard ceiling on an uncompressed data block; bounds the post-decompression
// allocation.  Larger values cannot be stored inline and must go to the vLog.
inline constexpr size_t kMaxDataBlockSize = 64 * 1024 * 1024; // 64MB

// On-disk header of a -Data.adb block: the uncompressed byte length.  The stored
// length comes from the index slot.  See SSTABLE_FORMAT.md section 1a.
inline constexpr size_t kDataBlockHeaderSize = sizeof(uint32_t);

// Appends the block header for `uncompressed_size` to *dst.
inline void append_data_block_header(std::string *dst, uint32_t uncompressed_size) {
    put_fixed_32(dst, uncompressed_size);
}

// Parses a block header from the front of `stored`, setting *uncompressed_size
// and *payload to the bytes that follow it.  Returns false if truncated.
inline bool parse_data_block_header(std::string_view stored, uint32_t *uncompressed_size, std::string_view *payload) {
    if (stored.size() < kDataBlockHeaderSize) { return false; }
    if (uncompressed_size != nullptr) { *uncompressed_size = decode_fixed_32(stored.data()); }
    if (payload != nullptr) { *payload = stored.substr(kDataBlockHeaderSize); }
    return true;
}

// Builds one uncompressed -Data.adb block from whole data records.  It performs
// no I/O and no compression; TableBuilder compresses and frames the result.
// Only Inline and Tombstone records belong here: blobs live in the vLog and
// Compressed is vLog-only.
class DataBlockBuilder {
  public:
    enum class AddResult {
        Added,   // record stored in the current block
        Full,    // current block is non-empty and the record would overflow it
        Invalid, // record type/key/size cannot be stored in a data block
    };

    // `target_size` is clamped to [1, kMaxDataBlockSize].
    explicit DataBlockBuilder(size_t target_size = kDefaultDataBlockSize);

    DataBlockBuilder(const DataBlockBuilder &) = delete;
    DataBlockBuilder &operator=(const DataBlockBuilder &) = delete;

    // Appends one whole record; records are never split across blocks.  When a
    // non-empty block would overflow, nothing is written and Full is returned so
    // the caller can flush and retry.  An empty block accepts one oversized
    // record up to kMaxDataBlockSize.  On Added, *in_block_offset (if non-null)
    // receives the record's offset inside the block.
    AddResult add(std::string_view key, std::string_view value, EntryType type, uint64_t timestamp,
                  uint32_t *in_block_offset);

    bool empty() const { return buffer_.empty(); }
    bool full() const { return sealed_ || buffer_.size() >= target_size_; }
    bool sealed() const { return sealed_; }

    // Uncompressed bytes built so far.
    size_t size() const { return buffer_.size(); }
    // Target (uncompressed) block size.
    size_t target_size() const { return target_size_; }
    // Number of records appended to the current block.
    size_t record_count() const { return record_count_; }

    // Seals the block and returns its uncompressed bytes.  Idempotent.
    std::string_view finish();

    // Clears the block for reuse.
    void reset();

  private:
    size_t target_size_;
    std::string buffer_;
    size_t record_count_ = 0;
    bool sealed_ = false;
};

// One decoded data-block record.  The views point into the block buffer.
struct DataBlockEntry {
    std::string_view key;
    std::string_view value;
    EntryType type = EntryType::Inline;
    uint64_t timestamp = 0;
    // Byte offset of the record inside the uncompressed block.
    uint32_t in_block_offset = 0;
};

// Parses and validates one uncompressed -Data.adb block.  It performs no I/O and
// no decompression; every record is CRC-checked, and valid() is false for a
// malformed block.
class DataBlockReader {
  public:
    explicit DataBlockReader(std::string_view block);

    DataBlockReader(const DataBlockReader &) = delete;
    DataBlockReader &operator=(const DataBlockReader &) = delete;

    bool valid() const { return valid_; }

    size_t size() const { return entries_.size(); }
    bool empty() const { return entries_.empty(); }

    const DataBlockEntry &entry(size_t index) const { return entries_[index]; }

    // Index of the first entry whose key is >= `target` under `cmp`, or size().
    size_t lower_bound(std::string_view target, const Comparator &cmp) const;

    // Finds the entry starting at `in_block_offset`; false when no record starts
    // there (which means the slot is corrupt).
    bool find_offset(uint32_t in_block_offset, size_t *index) const;

    // Heap-allocated iterator over the block in record order (caller deletes).
    // This reader and its buffer must outlive it.
    Iterator *new_iterator(Comparator comparator = Comparator{}) const;

  private:
    std::vector<DataBlockEntry> entries_;
    bool valid_ = false;
};

} // namespace ANCHORDB_NAMESPACE
