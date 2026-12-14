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

// Summary format; see SSTABLE_FORMAT.md.
inline constexpr char kSummaryMagic[4] = {'A', 'N', 'S', 'M'};
inline constexpr uint32_t kSummaryFormatVersion = 1;
// `crc` + `magic` + `format` + `codec` + `block_size` + `entry_count` each 4B
inline constexpr size_t kSummaryHeaderSize = 6 * sizeof(uint32_t); // 24B

struct SummaryEntry {
    std::string_view key;
    uint32_t block_offset;
    uint32_t stored_size;
};

// Builds the summary index: one entry per index block with the block's greatest key,
// absolute offset and on-disk size. Entries must be added in ascending key order.
class SummaryBuilder {
  public:
    explicit SummaryBuilder(uint32_t block_size, uint32_t compressor_id, size_t max_key_size);

    SummaryBuilder(const SummaryBuilder &) = delete;
    SummaryBuilder &operator=(const SummaryBuilder &) = delete;

    void reset() {
        buffer_.clear();
        entry_count_ = 0;
        offset_ = kSummaryHeaderSize;
    }

    uint32_t block_size() const { return block_size_; }
    uint32_t compressor_id() const { return compressor_id_; }
    size_t max_key_size() const { return max_key_size_; }

    // `size` is stored block-size on disk after compression if applied any
    bool add(std::string_view key, uint32_t block_offset, uint32_t size);

    // Returns the encoded summary buffer.  Valid until the next mutation.
    std::string_view finish() {
        write_header_();
        buffer_.resize(offset_);
        return buffer_;
    }

    size_t size() const { return entry_count_; }
    bool empty() const { return entry_count_ == 0; }
    size_t byte_size() const { return offset_; }

  private:
    void write_header_();

    uint32_t block_size_ = 0;
    uint32_t compressor_id_ = 0;
    size_t max_key_size_ = kDefaultMaxKeySize;
    std::string buffer_;
    size_t offset_ = kSummaryHeaderSize;
    size_t entry_count_ = 0;
};

class SummaryReader {
  public:
    explicit SummaryReader(std::string_view buffer, Comparator comparator = Comparator{});

    SummaryReader(const SummaryReader &) = delete;
    SummaryReader &operator=(const SummaryReader &) = delete;

    bool valid() const { return valid_; }
    uint32_t block_size() const { return block_size_; }

    uint32_t compressor_id() const { return compressor_id_; }

    // Returns false when the buffer is invalid or the target is past the last block.
    // `block_size` is the stored size fo the block after any compression if applied.
    bool seek(std::string_view target, uint64_t *block_offset, uint32_t *block_size) const;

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
    bool valid_;
};

} // namespace ANCHORDB_NAMESPACE
