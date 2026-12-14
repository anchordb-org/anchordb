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

#include "sstable/filter.h"
#include "anchordb/anchordb_namespace.h"
#include "util/coding.h"
#include "util/crc32.h"
#include <cstdint>
#include <cstring>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

FilterBuilder::FilterBuilder(const Filter &filter)
    : filter_(filter), enabled_(filter.create != nullptr && filter.id != 0x0) {}

void FilterBuilder::add(std::string_view user_key) {
    if (!enabled_) { return; }
    if (user_key == last_key_) { return; }

    keys_.emplace_back(user_key);
    last_key_.assign(user_key);
}

std::string_view FilterBuilder::finish() {
    if (finished_) { return buffer_; }
    finished_ = true;
    if (!enabled_) { return buffer_; }

    buffer_.clear();
    write_header_();

    if (!keys_.empty()) {
        std::vector<std::string_view> views(keys_.size());
        for (size_t i = 0; i < keys_.size(); ++i) { views[i] = keys_[i]; }
        filter_.create(filter_.state, views.data(), views.size(), &buffer_);
    }
    return buffer_;
}

void FilterBuilder::write_header_() {
    char scratch[16];
    std::memcpy(scratch + sizeof(uint32_t), kFilterMagic, sizeof(kFilterMagic));
    encode_fixed_32(scratch + 2 * sizeof(uint32_t), filter_.id);
    encode_fixed_32(scratch + 3 * sizeof(uint32_t), static_cast<uint32_t>(keys_.size()));
    uint32_t crc = mask(value(scratch + sizeof(uint32_t), 3 * sizeof(uint32_t)));
    encode_fixed_32(scratch, crc);
    buffer_.append(scratch);
}

FilterReader::FilterReader(const Filter &filter, std::string_view block) : filter_(filter) {
    if (filter_.id == 0x0 || filter_.key_may_match == nullptr) {
        valid_ = false;
        return;
    }
    if (block.size() < kFilterHeaderSize) {
        valid_ = false;
        return;
    }

    uint32_t stored_crc = decode_fixed_32(block.data());
    if (mask(value(block.data() + sizeof(uint32_t), 3 * sizeof(uint32_t))) != stored_crc) {
        valid_ = false;
        return;
    }

    if (std::memcmp(block.data() + sizeof(uint32_t), kFilterMagic, sizeof(kFilterMagic)) != 0) {
        valid_ = false;
        return;
    }

    uint32_t expected_filter_id = decode_fixed_32(block.data() + 2 * sizeof(uint32_t));
    if (filter_.id != expected_filter_id) {
        valid_ = false;
        return;
    }

    key_count_ = decode_fixed_32(block.data() + 3 * sizeof(uint32_t));
    filter_data_ = block.substr(kFilterHeaderSize);
    valid_ = true;
}

bool FilterReader::key_may_match(std::string_view user_key) const {
    if (!valid_) { return true; }
    if (key_count_ == 0) { return false; }
    if (filter_data_.empty()) { return true; } // stay conservative
    return filter_.key_may_match(filter_.state, user_key, filter_data_);
}

} // namespace ANCHORDB_NAMESPACE
