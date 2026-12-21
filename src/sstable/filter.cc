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

#include "anchordb/anchordb_namespace.h"
#include "sstable/filter.h"
#include <string_view>

namespace ANCHORDB_NAMESPACE {

void FilterBuilder::add(std::string_view key) {
    if (!enabled_) { return; }
    if (key == last_key_) { return; }

    keys_.emplace_back(key);
    last_key_.assign(key);
}

std::string_view FilterBuilder::finish() {
    if (finished_) { return buffer_; }
    finished_ = true;
    if (!enabled_) { return buffer_; }

    buffer_.clear();

    if (!keys_.empty()) {
        std::vector<std::string_view> views(keys_.size());
        for (size_t i = 0; i < keys_.size(); ++i) { views[i] = keys_[i]; }
        filter_.create(filter_.state, views.data(), views.size(), &buffer_);
    }

    return buffer_;
}

FilterReader::FilterReader(const Filter &filter, std::string_view filter_data, uint32_t filter_id, uint32_t key_count)
    : filter_(filter), filter_data_(filter_data), key_count_(key_count), valid_(false) {
    if (filter_.id == 0x0 || filter_.key_may_match == nullptr) { return; }
    if (filter_.id != filter_id) { return; }
    valid_ = true;
}

bool FilterReader::key_may_match(std::string_view key) const {
    if (!valid_) { return true; }
    if (key_count_ == 0) { return false; }
    if (filter_data_.empty()) { return true; } // stay conservative
    return filter_.key_may_match(filter_.state, key, filter_data_);
}

} // namespace ANCHORDB_NAMESPACE
