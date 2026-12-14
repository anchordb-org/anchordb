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

// filter format; see SSTABLE_FORMAT.md;
inline constexpr char kFilterMagic[4] = {'A', 'N', 'D', 'F'};
// `crc` + `magic` + `filter_id` + `key_count`
inline constexpr size_t kFilterHeaderSize = sizeof(uint32_t) + sizeof(kFilterMagic) + 2 * sizeof(uint32_t); // 16B

class FilterBuilder {
  public:
    explicit FilterBuilder(const Filter &filter);

    FilterBuilder(const FilterBuilder &) = delete;
    FilterBuilder &operator=(const FilterBuilder &) = delete;

    void add(std::string_view user_key);
    bool enabled() const { return enabled_; }
    size_t size() const { return keys_.size(); }
    std::string_view finish();

  private:
    void write_header_();

    Filter filter_;
    bool enabled_;
    std::vector<std::string> keys_;
    std::string last_key_;
    std::string buffer_;
    bool finished_ = false;
};

class FilterReader {
  public:
    FilterReader(const Filter &filter, std::string_view block);

    bool valid() const { return valid_; }

    // False only if `user_key` is definitely absent; or we stay conservative
    bool key_may_match(std::string_view user_key) const;

  private:
    Filter filter_;
    std::string_view filter_data_;
    uint32_t key_count_ = 0;
    bool valid_;
};

} // namespace ANCHORDB_NAMESPACE
