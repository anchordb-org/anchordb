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

inline constexpr size_t kDefaultDataBlockSize = 16 * 1024;
inline constexpr size_t kMaxDataBlockSize = 4 * 1024 * 1024;
inline constexpr size_t kDataBlockInnerTrailerSize = sizeof(uint32_t);
inline constexpr size_t kDataBlockHeaderSize = sizeof(uint8_t) + 3 * sizeof(uint8_t) + 2 * sizeof(uint64_t);

struct BlobHandle {
    uint64_t file_id = 0;
    uint64_t offset = 0;
    uint64_t size = 0;
};

struct DataBlockEntry {
    std::string_view key;
    std::string_view value;
};

class DataBlockBuilder {
  public:
    explicit DataBlockBuilder(size_t block_size = kDefaultDataBlockSize, size_t max_key_size = kDefaultMaxKeySize)
        : block_size_(block_size == 0 ? kDefaultDataBlockSize : block_size), max_key_size_(max_key_size) {}

    DataBlockBuilder(const DataBlockBuilder &) = delete;
    DataBlockBuilder &operator=(const DataBlockBuilder &) = delete;

    bool add_inline(std::string_view key, std::string_view value);
    bool add_blob(std::string_view key, const BlobHandle &handle);

    bool sealed() const noexcept { return sealed_; }
    bool finished() const noexcept { return finished_; }
    bool empty() const noexcept { return offsets_.empty(); }
    size_t size() const noexcept { return offsets_.size(); }
    size_t block_size() const noexcept { return block_size_; }
    size_t max_key_size() const noexcept { return max_key_size_; }
    size_t total_size() const noexcept { return block_.size(); }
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

class DataBlockReader {
  public:
    explicit DataBlockReader(std::string_view body);

    DataBlockReader(const DataBlockReader &) = delete;
    DataBlockReader &operator=(const DataBlockReader &) = delete;

    bool valid() const noexcept { return valid_; }
    bool empty() const noexcept { return slot_count_ == 0; }
    size_t size() const noexcept { return slot_count_; }

    size_t lower_bound(std::string_view target, const Comparator &cmp) const;
    DataBlockEntry entry(size_t index) const;
    std::string_view key(size_t index) const;

    static bool decode_blob(std::string_view value, BlobHandle *handle);
    bool blob_entry(size_t index, BlobHandle *handle) const;
    Iterator *new_iterator(Comparator comparator = Comparator{}) const;

  private:
    uint32_t offset_at(size_t index) const noexcept;

    std::string_view body_;
    size_t offsets_offset_ = 0;
    size_t entries_size_ = 0;
    uint32_t slot_count_ = 0;
    bool valid_ = false;
};

} // namespace ANCHORDB_NAMESPACE
