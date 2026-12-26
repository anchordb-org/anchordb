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
#include "sstable/block_cache.h"
#include "sstable/filter.h"
#include "sstable/summary.h"
#include <cstdint>
#include <string>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

class IndexReaderIterator;
class CompressorRegistry;
struct IndexBlockEntry;

class IndexReader {
  public:
    IndexReader(Env *env, const std::string &filename, const Comparator &comparator = Comparator{},
                CompressorRegistry *compressor_registry = nullptr, const Filter &filter = Filter{},
                BlockCache *block_cache = nullptr, uint64_t table_id = 0, BatchReader *batch_reader = nullptr);

    ~IndexReader();

    IndexReader(const IndexReader &) = delete;
    IndexReader &operator=(const IndexReader &) = delete;

    bool valid() const { return valid_; }
    const Status &status() const { return status_; }
    size_t block_count() const { return summary_ == nullptr ? 0 : summary_->size(); }
    size_t cache_charge() const { return sizeof(IndexReader) + summary_buffer_.size() + filter_buffer_.size(); }
    uint8_t compressor_id() const { return static_cast<uint8_t>(compressor_id_); }
    uint8_t filter_id() const { return static_cast<uint8_t>(filter_id_); }
    bool key_may_match(std::string_view key) const { return filter_ == nullptr || filter_->key_may_match(key); }
    bool lookup_pending() const { return lookup_state_ == LookupState::Pending; }
    bool lookup_completed() const;
    void abort_lookup();

    size_t summary_lower_bound(std::string_view key) const;
    SummaryEntry summary_entry(size_t block_index) const;
    Status read_block(size_t block_index, BlockCache::Handle *pin, std::string *scratch, std::string_view *out) const;
    Status lookup(std::string_view key, IndexBlockEntry *entry) const;
    Status prepare_lookup(std::string_view key);
    Status resolve_lookup(std::string_view key, IndexBlockEntry *entry);

    Iterator *new_iterator(Comparator comparator = Comparator{}) const;

  private:
    friend class IndexReaderIterator;

    enum class LookupState { Idle, Pending, Ready };

    Status decode_block_(std::string_view stored, std::string *plain) const;
    bool cache_lookup_(uint64_t offset, BlockCache::Handle *handle) const;
    void cache_store_(uint64_t offset, std::string_view block) const;
    void reset_lookup_();

    RandFile *index_file_ = nullptr;
    Comparator comparator_;
    CompressorRegistry *compressor_registry_ = nullptr;
    BlockCache *block_cache_ = nullptr;
    uint64_t table_id_ = 0;
    BatchReader *batch_reader_ = nullptr;
    CompressorType compressor_id_ = CompressorType::None;
    FilterType filter_id_ = FilterType::None;
    std::string summary_buffer_;
    SummaryReader *summary_ = nullptr;
    std::string filter_buffer_;
    FilterReader *filter_ = nullptr;
    Status status_;
    bool valid_ = false;

    LookupState lookup_state_ = LookupState::Idle;
    uint64_t lookup_offset_ = 0;
    uint64_t lookup_size_ = 0;
    std::string lookup_raw_;
    std::string lookup_plain_;
    Status lookup_op_status_;
    size_t lookup_bytes_read_ = 0;
    bool lookup_done_ = false;
    BlockCache::Handle lookup_pin_;
};

} // namespace ANCHORDB_NAMESPACE
