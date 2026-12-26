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
#include "anchordb/env.h"
#include "anchordb/filter.h"
#include "anchordb/iterator.h"
#include "anchordb/status.h"
#include "sstable/filter.h"
#include "sstable/summary.h"
#include <cstdint>
#include <string>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

class IndexReaderIterator;
class CompressorRegistry;

class IndexReader {
  public:
    IndexReader(Env *env, const std::string &filename, const Comparator &comparator = Comparator{},
                CompressorRegistry *compressor_registry = nullptr, const Filter &filter = Filter{});

    ~IndexReader() {
        delete summary_;
        delete filter_;
        delete index_file_;
    }

    IndexReader(const IndexReader &) = delete;
    IndexReader &operator=(const IndexReader &) = delete;

    bool valid() const { return valid_; }
    const Status &status() const { return status_; }
    size_t block_count() const { return summary_ == nullptr ? 0 : summary_->size(); }
    uint8_t compressor_id() const { return static_cast<uint8_t>(compressor_id_); }
    uint8_t filter_id() const { return static_cast<uint8_t>(filter_id_); }
    bool key_may_match(std::string_view key) const { return filter_ == nullptr || filter_->key_may_match(key); }

    Iterator *new_iterator(Comparator comparator = Comparator{}) const;

  private:
    friend class IndexReaderIterator;

    Status read_block_(size_t block_index, std::string *stored_buf, std::string *plain_buf,
                       std::string_view *out) const;

    RandFile *index_file_ = nullptr;
    Comparator comparator_;
    CompressorRegistry *compressor_registry_ = nullptr;
    CompressorType compressor_id_ = CompressorType::None;
    FilterType filter_id_ = FilterType::None;
    std::string summary_buffer_;
    SummaryReader *summary_ = nullptr;
    std::string filter_buffer_;
    FilterReader *filter_ = nullptr;
    Status status_;
    bool valid_ = false;
};

} // namespace ANCHORDB_NAMESPACE
