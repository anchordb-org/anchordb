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
#include "sstable/sstable_common.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ANCHORDB_NAMESPACE {

inline constexpr size_t kDefaultIndexBlockSize = 4096;
inline constexpr size_t kIndexBlockAlignment = kDirectIoAlignment;
inline constexpr size_t kMinIndexBlockSize = kIndexBlockAlignment;
inline constexpr size_t kMaxIndexBlockSize = 64 * 1024;
inline constexpr size_t kIndexBlockFooterSize = 2 * sizeof(uint32_t);

inline size_t round_index_block_size(size_t block_size) noexcept {
    if (block_size < kMinIndexBlockSize) { block_size = kMinIndexBlockSize; }
    if (block_size > kMaxIndexBlockSize) { block_size = kMaxIndexBlockSize; }
    const size_t aligned = static_cast<size_t>(align_up(block_size));
    return aligned > kMaxIndexBlockSize ? kMaxIndexBlockSize : aligned;
}

struct IndexBlockEntry {
    std::string_view key;
    EntryType type = EntryType::Tombstone;
    uint64_t timestamp = 0;
    uint64_t data_block_offset = 0;
    uint64_t data_block_size = 0;
    uint32_t data_slot_index = 0;

    bool is_tombstone() const noexcept { return type == EntryType::Tombstone; }
};

class IndexBlockBuilder {
  public:
    explicit IndexBlockBuilder(size_t block_size = kDefaultIndexBlockSize, size_t max_key_size = kDefaultMaxKeySize)
        : block_size_(block_size), max_key_size_(max_key_size) {}

    IndexBlockBuilder(const IndexBlockBuilder &) = delete;
    IndexBlockBuilder &operator=(const IndexBlockBuilder &) = delete;

    bool add(std::string_view key, EntryType type, uint64_t timestamp, uint64_t data_block_offset,
             uint64_t data_block_size, uint32_t data_slot_index);
    bool add(const IndexBlockEntry &entry) {
        return add(entry.key, entry.type, entry.timestamp, entry.data_block_offset, entry.data_block_size,
                   entry.data_slot_index);
    }

    bool sealed() const noexcept { return sealed_; }
    bool finished() const noexcept { return finished_; }
    bool empty() const noexcept { return offsets_.empty(); }
    size_t size() const noexcept { return offsets_.size(); }
    size_t block_size() const noexcept { return block_size_; }
    size_t max_key_size() const noexcept { return max_key_size_; }
    std::string_view last_key() const noexcept;

    std::string_view finish();
    void reset() noexcept;

  private:
    size_t block_size_;
    size_t max_key_size_;
    std::string entries_;
    std::string block_;
    std::vector<uint32_t> offsets_;
    bool sealed_ = false;
    bool finished_ = false;
};

class IndexBlockReader {
  public:
    explicit IndexBlockReader(std::string_view block);

    IndexBlockReader(const IndexBlockReader &) = delete;
    IndexBlockReader &operator=(const IndexBlockReader &) = delete;

    bool valid() const noexcept { return valid_; }
    bool empty() const noexcept { return slot_count_ == 0; }
    size_t size() const noexcept { return slot_count_; }

    size_t lower_bound(std::string_view target, const Comparator &cmp) const;
    IndexBlockEntry entry(size_t index) const;
    std::string_view key(size_t index) const;
    Iterator *new_iterator(Comparator comparator = Comparator{}) const;

  private:
    uint32_t offset_at(size_t index) const noexcept;

    std::string_view block_;
    size_t offsets_offset_ = 0;
    size_t entries_size_ = 0;
    uint32_t slot_count_ = 0;
    bool valid_ = false;
};

} // namespace ANCHORDB_NAMESPACE
