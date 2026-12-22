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
#include "anchordb/filter.h"
#include "anchordb/status.h"
#include "sstable/filter.h"
#include "sstable/index_block.h"
#include "sstable/index_summary.h"
#include "sstable/sstable_common.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

// Index format; see SSTABLE_FORMAT.md.
inline constexpr char kIndexMagic[4] = {'A', 'N', 'D', 'I'};
inline constexpr uint32_t kIndexFormatVersion = 1;
// `magic` + `version` (4B each) + `summary_offset` (8B) + `summary_size` (4B) +
// `filter_offset` (8B) + `filter_size` + `compressor_id` + `block_size` + `block_count` +
// `filter_id` + `key_count` (4B each)
inline constexpr size_t kIndexFooterSize =
    2 * sizeof(uint32_t) + sizeof(uint64_t) + sizeof(uint32_t) + sizeof(uint64_t) + 6 * sizeof(uint32_t); // 52B

class IndexWriter {
  public:
    IndexWriter(Env *env, const std::string &filename, size_t buffer_size, const Compressor &compressor,
                const Filter &filter, int *compression_level = nullptr, size_t block_size = kDefaultIndexBlockSize,
                size_t max_key_size = kKeyMaxSize);

    ~IndexWriter() { close_index_(); }

    IndexWriter(const IndexWriter &) = delete;
    IndexWriter &operator=(const IndexWriter &) = delete;

    void add(std::string_view key, IndexValueHandle handle, uint64_t timestamp);
    void finish();

    const Status &status() const { return status_; }
    bool finished() const { return finished_; }

  private:
    void flush_block_();
    void close_index_() {
        if (index_file_ == nullptr) { return; }
        (void)index_file_->close();
        delete index_file_;
        index_file_ = nullptr;
    }

    WritableFile *index_file_ = nullptr;
    uint32_t block_size_;
    uint32_t filter_id_;
    Compressor compressor_;
    int default_compression_level_ = 1;
    int *compression_level_ = nullptr;
    IndexBlockBuilder index_block_builder_;
    IndexSummaryBuilder summary_builder_;
    FilterBuilder filter_builder_;
    std::string compressed_block_;
    uint64_t offset_{0};
    size_t block_count_{0};
    Status status_;
    bool finished_{false};
};

} // namespace ANCHORDB_NAMESPACE
