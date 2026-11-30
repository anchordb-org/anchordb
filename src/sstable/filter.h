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
#include "anchordb/filter.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ANCHORDB_NAMESPACE {

// On-disk filter file layout; see SSTABLE_FORMAT.md section 4.
inline constexpr char kFilterMagic[4] = {'A', 'N', 'D', 'F'};
inline constexpr size_t kFilterHeaderSize = sizeof(kFilterMagic) + 1 + sizeof(uint32_t); // magic + name_len + count

// Builds the filter file for one SSTable.  Keys are buffered and one filter is
// created in finish(); they must arrive in ascending index order, and
// consecutive duplicates are dropped.  With a disabled Filter (null
// create_filter/name) the builder buffers nothing and finish() returns empty,
// so no filter file is written.
class FilterBuilder {
  public:
    explicit FilterBuilder(const Filter &filter);

    FilterBuilder(const FilterBuilder &) = delete;
    FilterBuilder &operator=(const FilterBuilder &) = delete;

    // True when create_filter and name are both non-null.
    bool enabled() const { return enabled_; }

    // Adds one user key.  No-op when disabled.
    void add(std::string_view user_key);

    // Number of distinct keys collected.
    size_t count() const { return keys_.size(); }

    // Serializes the filter; idempotent, and empty when disabled.
    const std::string &finish();

  private:
    Filter filter_;
    bool enabled_;
    std::vector<std::string> keys_;
    std::string last_key_;
    bool has_last_key_ = false;
    std::string block_;
    bool finished_ = false;
};

// Answers membership queries for one table from a filter file produced by
// FilterBuilder.  `block` is borrowed and must outlive the reader.
class FilterReader {
  public:
    // Valid only if `block` is well-formed and its embedded name matches
    // `filter`.
    FilterReader(const Filter &filter, std::string_view block);

    // True if the block is well-formed and matches the supplied Filter.
    bool valid() const { return valid_; }

    // False only if `user_key` is definitely absent; conservative (true) when
    // the reader is invalid, so a bad filter never hides a key.
    bool key_may_match(std::string_view user_key) const;

  private:
    Filter filter_;
    std::string_view filter_data_;
    uint32_t key_count_ = 0;
    bool valid_ = false;
};

} // namespace ANCHORDB_NAMESPACE
