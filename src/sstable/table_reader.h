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
#include "db/db_format.h"
#include "sstable/block_cache.h"
#include "sstable/data_block.h"
#include "sstable/filter.h"
#include "sstable/index_block.h"
#include "sstable/summary.h"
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
    TableReader(Env *env, const std::string &data_filename, const std::string &index_filename, uint64_t table_id,
                BlockCache *block_cache, VlogReaderCache *vlog_cache, const Comparator &comparator = Comparator{},
                CompressorRegistry *compressor_registry = nullptr, const Filter &filter = Filter{});

    ~TableReader();

    TableReader(const TableReader &) = delete;
    TableReader &operator=(const TableReader &) = delete;

    bool valid() const { return valid_; }
    const Status &status() const { return status_; }
    size_t block_count() const { return summary_ == nullptr ? 0 : summary_->size(); }
    size_t cache_charge() const { return sizeof(TableReader) + summary_buffer_.size() + filter_buffer_.size(); }
    bool key_may_match(std::string_view key) const { return filter_ == nullptr || filter_->key_may_match(key); }

    Status get(std::string_view key, TableReaderEntry *out) const;
    Iterator *new_iterator(Comparator comparator = Comparator{}) const;

  private:
    friend class TableReaderIterator;

    bool cache_lookup_(uint64_t offset, BlockType type, BlockCache::Handle *handle) const;
    void cache_store_(uint64_t offset, BlockType type, std::string_view block) const;

    Status read_index_block_(uint64_t block_offset, uint64_t stored_size, BlockCache::Handle *pin, std::string *scratch,
                             std::string_view *out) const;
    Status read_data_block_(const IndexBlockEntry &entry, BlockCache::Handle *pin, std::string *scratch,
                            std::string_view *out) const;
    Status read_entry_value_(const IndexBlockEntry &entry, std::string *value) const;
    Status read_blob_(const IndexBlockEntry &entry, const BlobHandle &handle, std::string *value) const;

    Env *env_ = nullptr;
    std::string data_filename_;
    std::string index_filename_;
    uint64_t table_id_ = 0;
    BlockCache *block_cache_ = nullptr;
    VlogReaderCache *vlog_cache_ = nullptr;

    Comparator comparator_;
    CompressorRegistry *compressor_registry_ = nullptr;
    CompressorType index_compressor_id_ = CompressorType::None;
    Filter filter_spec_;
    FilterType filter_id_ = FilterType::None;

    RandFile *data_file_ = nullptr;
    RandFile *index_file_ = nullptr;
    uint64_t data_file_size_ = 0;
    uint64_t index_file_size_ = 0;

    std::string summary_buffer_;
    SummaryReader *summary_ = nullptr;
    std::string filter_buffer_;
    FilterReader *filter_ = nullptr;

    Status status_;
    bool valid_ = false;
};

} // namespace ANCHORDB_NAMESPACE
