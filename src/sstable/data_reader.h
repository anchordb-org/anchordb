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
#include "anchordb/env.h"
#include "anchordb/status.h"
#include "sstable/block_cache.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

class CompressorRegistry;

struct DataBlockLocator {
    uint64_t offset = 0;
    uint64_t size = 0;
    uint32_t slot = 0;
};

class DataReader {
  public:
    DataReader(Env *env, const std::string &filename, uint64_t table_id, BlockCache *block_cache,
               CompressorRegistry *compressor_registry = nullptr, BatchReader *batch_reader = nullptr);

    ~DataReader();

    DataReader(const DataReader &) = delete;
    DataReader &operator=(const DataReader &) = delete;

    bool valid() const { return valid_; }
    const Status &status() const { return status_; }
    size_t cache_charge() const { return sizeof(DataReader); }
    bool read_pending() const { return read_state_ == ReadState::Pending; }
    bool read_completed() const;
    void abort_read();

    Status get(std::string_view key, const DataBlockLocator &locator, std::string *value) const;
    Status prepare_read(const DataBlockLocator &locator);
    Status resolve_read(std::string_view key, std::string *value);

  private:
    enum class ReadState { Idle, Pending, Ready };

    bool cache_lookup_(uint64_t offset, BlockCache::Handle *handle) const;
    void cache_store_(uint64_t offset, std::string_view block) const;
    void reset_read_();

    Status decode_block_(std::string_view frame, std::string *decoded) const;
    Status read_block_(const DataBlockLocator &locator, BlockCache::Handle *pin, std::string *scratch,
                       std::string_view *out) const;
    Status extract_entry_(std::string_view body, const DataBlockLocator &locator, std::string_view key,
                          std::string *value) const;

    Env *env_ = nullptr;
    std::string filename_;
    uint64_t table_id_ = 0;
    BlockCache *block_cache_ = nullptr;
    CompressorRegistry *compressor_registry_ = nullptr;
    BatchReader *batch_reader_ = nullptr;

    RandFile *data_file_ = nullptr;
    uint64_t data_file_size_ = 0;
    Status status_;
    bool valid_ = false;

    ReadState read_state_ = ReadState::Idle;
    DataBlockLocator read_locator_;
    std::string raw_buffer_;
    std::string plain_buffer_;
    Status op_status_;
    size_t bytes_read_ = 0;
    bool done_ = false;
    BlockCache::Handle pin_;
};

} // namespace ANCHORDB_NAMESPACE
