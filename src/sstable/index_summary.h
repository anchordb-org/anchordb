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
#include "sstable/sstable_common.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ANCHORDB_NAMESPACE {

struct IndexSummaryEntry {
    std::string_view key;
    uint64_t block_offset;
    uint32_t stored_size;
};

class IndexSummaryBuilder {
  public:
    explicit IndexSummaryBuilder(size_t block_size, size_t max_key_size = kKeyMaxSize)
        : block_size_(static_cast<uint32_t>(block_size)), max_key_size_(max_key_size) {
        buffer_.resize(256);
    }

    IndexSummaryBuilder(const IndexSummaryBuilder &) = delete;
    IndexSummaryBuilder &operator=(const IndexSummaryBuilder &) = delete;

    bool add(std::string_view key, uint64_t block_offset, uint32_t block_size);
    size_t size() const { return entry_count_; }
    bool empty() const { return entry_count_ == 0; }
    size_t byte_size() const { return offset_; }
    uint32_t block_size() const { return block_size_; }
    size_t max_key_size() const { return max_key_size_; }

    std::string_view finish() {
        buffer_.resize(offset_);
        return buffer_;
    }

    void reset() {
        buffer_.clear();
        entry_count_ = 0;
        offset_ = 0;
    }

  private:
    size_t block_size_{0};
    size_t max_key_size_ = kKeyMaxSize;
    std::string buffer_;
    size_t offset_ = 0;
    size_t entry_count_ = 0;
};

class IndexSummaryReader {
  public:
    explicit IndexSummaryReader(std::string_view buffer, Comparator comparator = Comparator{});

    IndexSummaryReader(const IndexSummaryReader &) = delete;
    IndexSummaryReader &operator=(const IndexSummaryReader &) = delete;

    bool valid() const { return valid_; }

    // Returns false when the buffer is invalid or the target is past the last block.
    // `block_size` is the stored size fo the block after any compression if applied.
    bool seek(std::string_view target, uint64_t *block_offset, uint32_t *block_size) const;

    // Index of the first entry whose key is >= target, or size() when every
    // stored key is smaller (or the buffer is invalid).
    size_t lower_bound(std::string_view target) const;

    size_t size() const { return entries_.size(); }
    bool empty() const { return entries_.empty(); }

    const std::vector<IndexSummaryEntry> &entries() const { return entries_; }
    const IndexSummaryEntry &entry(size_t index) const { return entries_[index]; }

  private:
    Comparator comparator_;
    std::vector<IndexSummaryEntry> entries_;
    bool valid_;
};

} // namespace ANCHORDB_NAMESPACE
