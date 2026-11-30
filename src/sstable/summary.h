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
#include "db/db_format.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ANCHORDB_NAMESPACE {

// Summary format; see SSTABLE_FORMAT.md section 3.
inline constexpr uint32_t kSummaryMagic = 0x4D534E41; // "ANSM" in little-endian
inline constexpr uint32_t kSummaryFormatVersion = 2;
inline constexpr size_t kSummaryHeaderSize = 6 * sizeof(uint32_t); // 24 bytes

// Fixed on-disk sizes of an entry's non-key fields.
inline constexpr size_t kSummaryKeyLenSize = sizeof(uint32_t);         // 4 bytes
inline constexpr size_t kSummaryOffsetSize = sizeof(uint64_t);         // 8 bytes
inline constexpr size_t kSummaryCompressedSizeSize = sizeof(uint32_t); // 4 bytes

// One decoded summary entry.  `key` is a view into the reader's buffer.
struct SummaryEntry {
    std::string_view key;
    uint64_t block_offset;
    // On-disk (possibly compressed) size of the index block at block_offset.
    uint32_t compressed_size;
};

// Builds the summary (top-level) index: one entry per index block with the
// block's greatest key, absolute offset and on-disk size.  Entries must be added
// in ascending key order.
class SummaryBuilder {
  public:
    // `block_size` is the table's index-block segment size, `compressor_id` its
    // index codec (0 = verbatim), and `data_compressor_id`/`data_block_size`
    // describe the -Data.adb blocks.  `max_key_size` bounds separator keys and
    // must match the index-block limit.
    explicit SummaryBuilder(uint32_t block_size, uint32_t compressor_id, size_t max_key_size,
                            uint32_t data_compressor_id, uint32_t data_block_size);

    SummaryBuilder(const SummaryBuilder &) = delete;
    SummaryBuilder &operator=(const SummaryBuilder &) = delete;

    void reset() {
        buffer_.clear();
        entry_count_ = 0;
        write_header_();
    }

    // Index-block segment size this summary was built for.
    uint32_t block_size() const { return block_size_; }

    // Compressor id the index blocks were written with (0 = verbatim).
    uint32_t compressor_id() const { return compressor_id_; }

    // Codec used for -Data.adb blocks (0 = verbatim).
    uint32_t data_compressor_id() const { return data_compressor_id_; }

    // Uncompressed target size of a -Data.adb block.
    uint32_t data_block_size() const { return data_block_size_; }

    // Maximum accepted separator-key length in bytes.
    size_t max_key_size() const { return max_key_size_; }

    // Appends one entry.  Returns false (writing nothing) if the key exceeds
    // max_key_size().
    bool add(std::string_view key, uint64_t block_offset, uint32_t compressed_size);

    // Returns the encoded summary buffer.  Valid until the next mutation.
    std::string_view finish() const { return buffer_; }

    // Number of entries appended so far.
    size_t size() const { return entry_count_; }
    bool empty() const { return entry_count_ == 0; }
    // Total encoded byte length of the buffer (header + entries).
    size_t byte_size() const { return buffer_.size(); }

  private:
    // Appends the leading header to the buffer.
    void write_header_();

    uint32_t block_size_ = 0;
    uint32_t compressor_id_ = 0;
    uint32_t data_compressor_id_ = 0;
    uint32_t data_block_size_ = 0;
    size_t max_key_size_ = kDefaultMaxKeySize;
    std::string buffer_;
    size_t entry_count_ = 0;
};

// Parses a summary index buffer and resolves lookups to absolute block offsets.
// Views point into the supplied buffer, which must outlive the reader.  Ordering
// uses the supplied Comparator (null falls back to bytewise).
class SummaryReader {
  public:
    explicit SummaryReader(std::string_view buffer, Comparator comparator = Comparator{});

    SummaryReader(const SummaryReader &) = delete;
    SummaryReader &operator=(const SummaryReader &) = delete;

    // False if the buffer was truncated or otherwise malformed.
    bool valid() const { return valid_; }

    // Index-block segment size from the header; only meaningful when valid().
    uint32_t block_size() const { return block_size_; }

    // Index codec id from the header (0 = verbatim); only meaningful when
    // valid().
    uint32_t compressor_id() const { return compressor_id_; }

    // Codec used for -Data.adb blocks (0 = verbatim).
    uint32_t data_compressor_id() const { return data_compressor_id_; }

    // Uncompressed target size of a -Data.adb block.
    uint32_t data_block_size() const { return data_block_size_; }

    // Finds the first entry whose key is >= `target`.  Returns false when the
    // buffer is invalid or the target is past the last block.
    bool seek(std::string_view target, uint64_t *block_offset) const;

    // As above, also reporting the block's on-disk size.  Either output pointer
    // may be null.
    bool seek(std::string_view target, uint64_t *block_offset, uint32_t *compressed_size) const;

    // Index of the first entry whose key is >= target, or size() when every
    // stored key is smaller (or the buffer is invalid).
    size_t lower_bound(std::string_view target) const;

    size_t size() const { return entries_.size(); }
    bool empty() const { return entries_.empty(); }

    const std::vector<SummaryEntry> &entries() const { return entries_; }
    const SummaryEntry &entry(size_t index) const { return entries_[index]; }

  private:
    Comparator comparator_;
    std::vector<SummaryEntry> entries_;
    uint32_t block_size_ = 0;
    uint32_t compressor_id_ = 0;
    uint32_t data_compressor_id_ = 0;
    uint32_t data_block_size_ = 0;
    bool valid_;
};

} // namespace ANCHORDB_NAMESPACE
