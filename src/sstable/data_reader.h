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
#include "anchordb/iterator.h"
#include "anchordb/status.h"
#include "sstable/data_summary.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

class DataReader {
  public:
    DataReader(Env *env, const std::string &filename, const Comparator &comparator = Comparator{},
               const Compressor &compressor = Compressor{});

    ~DataReader();

    DataReader(const DataReader &) = delete;
    DataReader &operator=(const DataReader &) = delete;

    size_t block_count() const { return summary_ == nullptr ? 0 : summary_->size(); }
    bool valid() const { return valid_; }
    const Status &status() const { return status_; }
    uint32_t compressor_id() const { return compressor_id_; }

    Iterator *new_iterator(Comparator comparator = Comparator{}) const;

  private:
    friend class DataReaderIterator;

    Status read_block_(size_t block_index, std::string *stored_buf, std::string_view *out) const;

    RandFile *data_file_ = nullptr;
    Comparator comparator_;
    Compressor compressor_;
    uint32_t compressor_id_ = 0;
    uint64_t file_size_ = 0;
    uint64_t summary_offset_ = 0;
    uint32_t block_count_ = 0;
    std::string summary_buffer_;
    DataSummaryReader *summary_ = nullptr;
    Status status_;
    bool valid_ = false;
};

} // namespace ANCHORDB_NAMESPACE
