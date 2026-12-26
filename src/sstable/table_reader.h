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
#include "anchordb/env.h"
#include "anchordb/filter.h"
#include "anchordb/iterator.h"
#include "anchordb/status.h"
#include "db/db_format.h"
#include "sstable/block_cache.h"
#include "sstable/data_block.h"
#include "sstable/data_reader.h"
#include "sstable/index_block.h"
#include "sstable/index_reader.h"
#include "sstable/vlog_cache.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

struct TableReaderEntry {
    EntryType type = EntryType::Tombstone;
    uint64_t timestamp = 0;
    std::string value;
};

class CompressorRegistry;

class TableReader {
  public:
    enum class AsyncState { Idle, IndexPending, IndexReady, DataPending, DataReady, Done, Failed };

    TableReader(Env *env, const std::string &data_filename, const std::string &index_filename, uint64_t table_id,
                BlockCache *block_cache, VlogReaderCache *vlog_cache, const Comparator &comparator = Comparator{},
                CompressorRegistry *compressor_registry = nullptr, const Filter &filter = Filter{},
                BatchReader *batch_reader = nullptr);

    ~TableReader();

    TableReader(const TableReader &) = delete;
    TableReader &operator=(const TableReader &) = delete;

    bool valid() const { return valid_; }
    const Status &status() const { return status_; }
    size_t block_count() const { return index_reader_ == nullptr ? 0 : index_reader_->block_count(); }
    size_t cache_charge() const {
        return sizeof(TableReader) + (index_reader_ == nullptr ? 0 : index_reader_->cache_charge()) +
               (data_reader_ == nullptr ? 0 : data_reader_->cache_charge());
    }
    bool key_may_match(std::string_view key) const {
        return index_reader_ == nullptr || index_reader_->key_may_match(key);
    }
    AsyncState async_state() const { return async_state_; }

    Status get(std::string_view key, TableReaderEntry *out) const;
    Iterator *new_iterator(Comparator comparator = Comparator{}) const;

    Status prepare_index(std::string_view key);
    Status prepare_data();
    Status finish_get(TableReaderEntry *out);
    void abort_async();

  private:
    friend class TableReaderIterator;

    void reset_async_();
    Status fail_async_(const Status &s);

    Status read_entry_value_(const IndexBlockEntry &entry, std::string *value) const;
    Status read_blob_(const IndexBlockEntry &entry, const BlobHandle &handle, std::string *value) const;

    Env *env_ = nullptr;
    std::string data_filename_;
    uint64_t table_id_ = 0;
    BlockCache *block_cache_ = nullptr;
    VlogReaderCache *vlog_cache_ = nullptr;
    BatchReader *batch_reader_ = nullptr;

    Comparator comparator_;
    CompressorRegistry *compressor_registry_ = nullptr;

    IndexReader *index_reader_ = nullptr;
    DataReader *data_reader_ = nullptr;

    Status status_;
    bool valid_ = false;

    AsyncState async_state_ = AsyncState::Idle;
    Status async_status_;
    std::string async_key_;
    IndexBlockEntry async_entry_;
};

} // namespace ANCHORDB_NAMESPACE
