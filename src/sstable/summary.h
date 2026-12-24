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
#include "sstable/sstable_common.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ANCHORDB_NAMESPACE {

inline constexpr size_t kDefaultSummaryMaxKeySize = kDefaultMaxKeySize;
inline constexpr size_t kSummaryTrailerSize = 2 * sizeof(uint32_t);

struct SummaryEntry {
    std::string_view key;
    uint64_t block_offset = 0;
    uint64_t stored_size = 0;
};

class SummaryBuilder {
  public:
    explicit SummaryBuilder(size_t max_key_size = kDefaultSummaryMaxKeySize) : max_key_size_(max_key_size) {}

    SummaryBuilder(const SummaryBuilder &) = delete;
    SummaryBuilder &operator=(const SummaryBuilder &) = delete;

    bool add(std::string_view key, uint64_t block_offset, uint64_t stored_size);

    bool empty() const noexcept { return offsets_.empty(); }
    size_t size() const noexcept { return offsets_.size(); }
    size_t byte_size() const noexcept { return block_.size(); }
    size_t max_key_size() const noexcept { return max_key_size_; }

    std::string_view finish();
    void reset() noexcept;

  private:
    size_t max_key_size_;
    std::string entries_;
    std::string block_;
    std::vector<uint32_t> offsets_;
};

class SummaryReader {
  public:
    explicit SummaryReader(std::string_view summary, Comparator comparator = Comparator{});

    SummaryReader(const SummaryReader &) = delete;
    SummaryReader &operator=(const SummaryReader &) = delete;

    bool valid() const noexcept { return valid_; }
    bool empty() const noexcept { return entry_count_ == 0; }
    size_t size() const noexcept { return entry_count_; }

    bool seek(std::string_view target, uint64_t *block_offset, uint64_t *stored_size) const;
    size_t lower_bound(std::string_view target) const;
    SummaryEntry entry(size_t index) const;
    std::string_view key(size_t index) const;
    Iterator *new_iterator(Comparator comparator = Comparator{}) const;

  private:
    uint32_t offset_at(size_t index) const noexcept;

    std::string_view summary_;
    Comparator comparator_;
    size_t offsets_offset_ = 0;
    size_t entries_size_ = 0;
    uint32_t entry_count_ = 0;
    bool valid_ = false;
};

} // namespace ANCHORDB_NAMESPACE
