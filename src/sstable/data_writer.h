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
#include "sstable/sstable_common.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

inline constexpr char kDataMagic[4] = {'A', 'N', 'D', 'D'};
inline constexpr uint8_t kDataFormatVersion = 1;
inline constexpr size_t kDataFileHeaderSize = sizeof(kDataMagic) + 4 * sizeof(uint8_t);

Status validate_data_file_header(std::string_view header);

class DataWriter {
  public:
    explicit DataWriter(Env *env, const std::string &filename, size_t buffer_size, const Compressor &compressor,
                        int compression_level = 1, size_t block_size = kDefaultDataBlockSize,
                        size_t max_key_size = kDefaultMaxKeySize);

    ~DataWriter() { close_data_(); }

    DataWriter(const DataWriter &) = delete;
    DataWriter &operator=(const DataWriter &) = delete;

    void add_inline(std::string_view key, std::string_view value);
    void add_blob(std::string_view key, const BlobHandle &handle);
    void flush();
    void finish();

    const Status &status() const { return status_; }
    bool finished() const { return finished_; }
    size_t block_count() const { return block_count_; }
    uint64_t bytes_written() const { return offset_; }
    uint64_t last_block_offset() const { return last_block_offset_; }
    uint64_t last_block_size() const { return last_block_size_; }

  private:
    template <typename AddFn> void add_(std::string_view key, AddFn &&fn);
    void flush_block_();
    void close_data_() {
        if (data_file_ == nullptr) { return; }
        (void)data_file_->close();
        delete data_file_;
        data_file_ = nullptr;
    }

    WritableFile *data_file_ = nullptr;
    CompressorType compressor_id_ = CompressorType::None;
    Compressor compressor_;
    int compression_level_ = 1;
    DataBlockBuilder data_block_builder_;
    std::string compressed_block_;
    uint64_t offset_ = 0;
    uint64_t last_block_offset_ = 0;
    uint64_t last_block_size_ = 0;
    size_t block_count_ = 0;
    Status status_;
    bool finished_ = false;
};

} // namespace ANCHORDB_NAMESPACE
