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
#include "anchordb/status.h"
#include "db/db_format.h"
#include "sstable/data_block.h"
#include "sstable/data_writer.h"
#include "sstable/index_block.h"
#include "sstable/index_writer.h"
#include "sstable/sstable_common.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ANCHORDB_NAMESPACE {

class TableWriter {
  public:
    TableWriter(Env *env, const std::string &data_filename, const std::string &index_filename,
                const Comparator &comparator = Comparator{}, const Compressor &index_compressor = Compressor{},
                const Compressor &data_compressor = Compressor{}, const Filter &filter = Filter{},
                int index_compression_level = 1, int data_compression_level = 1,
                size_t index_block_size = kDefaultIndexBlockSize, size_t data_block_size = kDefaultDataBlockSize,
                size_t max_key_size = kDefaultMaxKeySize, size_t index_buffer_size = 0, size_t data_buffer_size = 0);

    ~TableWriter();

    TableWriter(const TableWriter &) = delete;
    TableWriter &operator=(const TableWriter &) = delete;

    void add_inline(std::string_view key, std::string_view value, uint64_t timestamp);
    void add_blob(std::string_view key, const BlobHandle &handle, uint64_t timestamp);
    void add_tombstone(std::string_view key, uint64_t timestamp);
    void finish();
    void abort();

    const Status &status() const { return status_; }
    bool finished() const { return finished_; }
    bool aborted() const { return aborted_; }
    bool empty() const { return entry_count_ == 0; }

    size_t entry_count() const { return entry_count_; }
    size_t data_block_count() const { return data_writer_ != nullptr ? data_writer_->block_count() : 0; }
    size_t index_block_count() const { return index_writer_ != nullptr ? index_writer_->block_count() : 0; }
    uint64_t data_size() const { return data_writer_ != nullptr ? data_writer_->bytes_written() : 0; }
    uint64_t index_size() const { return index_writer_ != nullptr ? index_writer_->bytes_written() : 0; }
    uint64_t written_size() const { return data_size() + index_size(); }

    std::string_view smallest_key() const { return smallest_key_; }
    std::string_view largest_key() const { return largest_key_; }
    uint64_t min_ts() const { return min_ts_; }
    uint64_t max_ts() const { return max_ts_; }

  private:
    struct PendingEntry {
        std::string key;
        EntryType type = EntryType::Inline;
        uint64_t timestamp = 0;
        uint32_t slot_index = 0;
    };

    bool check_order_(std::string_view key, uint64_t timestamp);
    void note_entry_(std::string_view key, uint64_t timestamp);
    void append_index_entry_(std::string_view key, EntryType type, uint64_t timestamp, uint64_t block_offset,
                             uint64_t block_size, uint32_t slot_index);
    void append_data_record_(std::string_view key, EntryType type, uint64_t timestamp, std::string_view value,
                             const BlobHandle *blob);
    void emit_pending_(uint64_t block_offset, uint64_t block_size);
    void flush_pending_();

    Comparator comparator_;
    Env *env_ = nullptr;
    std::string data_filename_;
    std::string index_filename_;
    int index_compression_level_ = 1;
    int data_compression_level_ = 1;
    DataWriter *data_writer_ = nullptr;
    IndexWriter *index_writer_ = nullptr;

    // Entries for the data block currently buffered by data_writer_,
    // plus any tombstones that must follow them in index order.
    std::vector<PendingEntry> pending_;
    uint32_t current_slot_ = 0;

    std::string smallest_key_;
    std::string largest_key_;
    std::string last_key_;
    uint64_t min_ts_ = 0;
    uint64_t max_ts_ = 0;
    uint64_t last_timestamp_ = 0;
    size_t entry_count_ = 0;

    Status status_;
    bool finished_ = false;
    bool aborted_ = false;
    bool data_created_ = false;
    bool index_created_ = false;
};

} // namespace ANCHORDB_NAMESPACE
