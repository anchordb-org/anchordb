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
#include "anchordb/compressor.h"
#include "anchordb/iterator.h"
#include "sstable/sstable_common.h"
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace ANCHORDB_NAMESPACE {

inline constexpr size_t kDefaultDataBlockSize = 16 * 1024;   // 16KB
inline constexpr size_t kMaxDataBlockSize = 4 * 1024 * 1024; // 4MB
// `crc32`, `compressor_id`, `uncompressed_size`, `entry_count`
inline constexpr size_t kDataBlockHeaderSize = 4 * sizeof(uint32_t); // 16B

class DataBlockBuilder {
  public:
    explicit DataBlockBuilder(const Compressor &compressor, size_t target_size, int *compression_level = nullptr,
                              size_t max_key_size = kKeyMaxSize)
        : compressor_(compressor), compression_level_(compression_level),
          target_size_(target_size == 0 ? kDefaultDataBlockSize : std::min(target_size, kMaxDataBlockSize)),
          payload_capacity_(target_size_ > kDataBlockHeaderSize ? target_size_ - kDataBlockHeaderSize : 0),
          max_key_size_(max_key_size) {
        buffer_.resize(payload_capacity_);
    }

    DataBlockBuilder(const DataBlockBuilder &) = delete;
    DataBlockBuilder &operator=(const DataBlockBuilder &) = delete;

    bool add(std::string_view key, std::string_view value);
    bool sealed() const { return sealed_; }
    bool finished() const { return finished_; }
    bool compressed() const { return compressor_id_ != 0; }
    bool empty() const { return offset_ == 0; }
    size_t size() const { return offset_; }
    size_t entry_count() const { return entry_count_; }
    size_t target_size() const { return target_size_; }
    size_t total_size() const { return block_.size(); }

    std::string_view finish();
    void reset();
    std::string_view last_key() const;

  private:
    Compressor compressor_;
    int default_compression_level_ = 1;
    int *compression_level_ = nullptr;
    std::string buffer_;
    std::string compressed_buffer_;
    std::string block_;
    size_t target_size_{0};
    size_t payload_capacity_{0};
    size_t offset_{0};
    size_t entry_count_{0};
    size_t max_key_size_ = kKeyMaxSize;
    bool sealed_{false};
    bool finished_{false};
    uint32_t compressor_id_{0};
    uint64_t last_entry_offset{0};
};

struct DataBlockEntry {
    std::string_view key;
    std::string_view value;
    uint32_t in_block_offset = 0;
};

class DataBlockReader {
  public:
    explicit DataBlockReader(std::string_view block, const Compressor &compressor = Compressor{});

    DataBlockReader(const DataBlockReader &) = delete;
    DataBlockReader &operator=(const DataBlockReader &) = delete;

    bool valid() const { return valid_; }
    bool compressed() const { return compressor_id_ != 0; }
    uint32_t compressor_id() const { return compressor_id_; }
    size_t size() const { return entries_.size(); }
    bool empty() const { return entries_.empty(); }
    size_t entry_count() const { return entry_count_; }
    size_t uncompressed_size() const { return uncompressed_size_; }
    const DataBlockEntry &entry(size_t index) const { return entries_[index]; }

    // Index of the first entry whose key is >= target under cmp, or size().
    size_t lower_bound(std::string_view target, const Comparator &cmp) const;

    // Finds the entry starting at in_block_offset;
    bool find_offset(uint32_t in_block_offset, size_t *index) const;
    Iterator *new_iterator(Comparator comparator = Comparator()) const;

  private:
    bool parse_entries_();

    std::string_view block_;
    std::string storage_;
    std::string_view data_;
    std::vector<DataBlockEntry> entries_;
    size_t uncompressed_size_ = 0;
    size_t entry_count_ = 0;
    uint32_t compressor_id_ = 0;
    bool valid_ = false;
};

} // namespace ANCHORDB_NAMESPACE
