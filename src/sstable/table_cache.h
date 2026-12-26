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
#include "anchordb/cache.h"
#include "anchordb/comparator.h"
#include "anchordb/env.h"
#include "anchordb/filter.h"
#include "anchordb/status.h"
#include "cache/cache_key.h"
#include "cache/cache_wrapper.h"
#include "file/filename.h"
#include "sstable/block_cache.h"
#include "sstable/table_reader.h"
#include "sstable/vlog_cache.h"
#include "util/coding.h"
#include "util/compressor_registry.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace ANCHORDB_NAMESPACE {

class TableCache {
  public:
    TableCache(Env *env, std::string db_dir, const Comparator &comparator, CompressorRegistry *compressor_registry,
               const Filter &filter, BlockCache *block_cache, VlogReaderCache *vlog_cache, Cache *cache,
               BatchReader *batch_reader = nullptr)
        : env_(env), db_dir_(std::move(db_dir)), comparator_(comparator), compressor_registry_(compressor_registry),
          filter_(filter), block_cache_(block_cache), vlog_cache_(vlog_cache), cache_(cache), key_namespace_(cache),
          batch_reader_(batch_reader) {}

    ~TableCache() = default;

    TableCache(const TableCache &) = delete;
    TableCache &operator=(const TableCache &) = delete;

    class Handle {
      public:
        Handle() = default;

        TableReader *value() const {
            if (!pin_) { return nullptr; }
            return static_cast<TableReader *>(pin_.value());
        }
        explicit operator bool() const { return static_cast<bool>(pin_); }

      private:
        friend class TableCache;
        explicit Handle(Cache::Handle pin) : pin_(std::move(pin)) {}
        Cache::Handle pin_;
    };

    Status get(uint64_t table_number, Handle *handle) {
        if (handle == nullptr) { return Status::invalid_argument("TableCache: null handle"); }
        *handle = Handle();
        if (env_ == nullptr) { return Status::invalid_argument("TableCache: null env"); }
        if (block_cache_ == nullptr || vlog_cache_ == nullptr) {
            return Status::invalid_argument("TableCache: null block or vlog cache");
        }
        if (!cache_.valid()) { return Status::invalid_argument("TableCache: no cache"); }

        const std::string key = make_key(table_number);
        Cache::Handle pin = cache_.get(key);
        if (pin) {
            *handle = Handle(std::move(pin));
            return Status::ok();
        }

        TableReader *reader = new TableReader(env_, table_data_filename(db_dir_, table_number),
                                              table_index_filename(db_dir_, table_number), table_number, block_cache_,
                                              vlog_cache_, comparator_, compressor_registry_, filter_, batch_reader_);
        if (!reader->valid()) {
            const Status s = reader->status();
            delete reader;
            return s;
        }

        Cache::Handle inserted = cache_.insert(key, reader, reader->cache_charge(), &TableCache::delete_entry);
        if (!inserted) {
            delete reader;
            return Status::io_error("TableCache: failed to insert into cache");
        }
        *handle = Handle(std::move(inserted));
        return Status::ok();
    }

    Status erase(uint64_t table_number) {
        if (!cache_.valid()) { return Status::invalid_argument("TableCache: no cache"); }
        cache_.erase(make_key(table_number));
        return Status::ok();
    }

    size_t size() const { return cache_.valid() ? cache_.total_charge() : 0; }
    uint64_t namespace_id() const { return key_namespace_.id(); }

  private:
    std::string make_key(uint64_t table_number) const {
        std::string key;
        key.reserve(CacheKeyNamespace::kPrefixSize + sizeof(uint64_t));
        key_namespace_.append_prefix(&key);
        put_fixed_64(&key, table_number);
        return key;
    }

    static void delete_entry(void *value) { delete static_cast<TableReader *>(value); }

    Env *env_ = nullptr;
    std::string db_dir_;
    Comparator comparator_;
    CompressorRegistry *compressor_registry_ = nullptr;
    Filter filter_;
    BlockCache *block_cache_ = nullptr;
    VlogReaderCache *vlog_cache_ = nullptr;
    CacheWrapper cache_;
    CacheKeyNamespace key_namespace_;
    BatchReader *batch_reader_ = nullptr;
};

} // namespace ANCHORDB_NAMESPACE
