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
#include "anchordb/compressor.h"
#include "anchordb/env.h"
#include "anchordb/status.h"
#include "sstable/data_block.h"
#include "sstable/data_summary.h"
#include "sstable/sstable_common.h"
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

inline constexpr char kDataMagic[4] = {'A', 'N', 'D', 'D'};
inline constexpr uint32_t kDataFormatVersion = 2;
// `magic` + `version` (4B each) + `summary_offset` (8B) + `summary_size` (4B) +
// `compressor_id` (4B) + `block_count` (4B)
inline constexpr size_t kDataFooterSize = 2 * sizeof(uint32_t) + sizeof(uint64_t) + 3 * sizeof(uint32_t); // 28B

class DataWriter {
  public:
    explicit DataWriter(Env *env, const std::string &filename, size_t buffer_size, const Compressor &compressor,
                        int *compression_level = nullptr, size_t block_size = kDefaultDataBlockSize,
                        size_t max_key_size = kKeyMaxSize);

    ~DataWriter() { close_data_(); }

    DataWriter(const DataWriter &) = delete;
    DataWriter &operator=(const DataWriter &) = delete;

    void add(std::string_view key, std::string_view value);
    void finish();

    const Status &status() const { return status_; }
    bool finished() const { return finished_; }

  private:
    void flush_block_();
    void close_data_() {
        if (data_file_ == nullptr) { return; }
        (void)data_file_->close();
        delete data_file_;
        data_file_ = nullptr;
    }
    WritableFile *data_file_ = nullptr;
    size_t target_block_size_;
    Compressor compressor_;
    int default_compression_level_ = 1;
    int *compression_level_ = nullptr;
    DataBlockBuilder data_block_builder_;
    DataSummaryBuilder summary_builder_;
    uint64_t offset_{0};
    size_t block_count_{0};
    Status status_;
    bool finished_{false};
};

} // namespace ANCHORDB_NAMESPACE
