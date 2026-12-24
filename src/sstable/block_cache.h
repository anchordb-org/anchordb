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
#include "anchordb/status.h"
#include "cache/cache_key.h"
#include "cache/cache_wrapper.h"
#include "util/coding.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace ANCHORDB_NAMESPACE {

// Fixed-width key: namespace(8B), offset(8B), table_id(8B), type(1B).
inline constexpr size_t kBlockCacheKeySize = 3 * sizeof(uint64_t) + 1;

enum BlockType { Data = 0x0, Index = 0x1 };

struct BlockCacheKey {
    uint64_t offset;
    uint64_t table_id;
    BlockType type;
};

class BlockCache {
  public:
    BlockCache(Cache *cache) : cache_(cache), key_namespace_(cache) {}

    ~BlockCache() = default;

    BlockCache(const BlockCache &) = delete;
    BlockCache &operator=(const BlockCache &) = delete;

    class Handle {
      public:
        Handle() = default;

        std::string_view value() const {
            if (!pin_) { return {}; }
            const std::string *s = static_cast<const std::string *>(pin_.value());
            return s != nullptr ? std::string_view{*s} : std::string_view{};
        }
        BlockType type() const { return type_; }
        explicit operator bool() const { return static_cast<bool>(pin_); }

      private:
        friend class BlockCache;
        explicit Handle(Cache::Handle pin, BlockType type) : pin_(std::move(pin)), type_(type) {}
        Cache::Handle pin_;
        BlockType type_ = BlockType::Data;
    };

    Status put(const BlockCacheKey &key, std::string_view block) {
        if (!cache_.valid()) { return Status::invalid_argument("BlockCache: no cache"); }

        const std::string cache_key = make_key(key);
        if (cache_.get(cache_key)) { return Status::ok(); }

        std::string *owned = new std::string(block);
        Cache::Handle inserted = cache_.insert(cache_key, owned, owned->size(), &BlockCache::delete_entry);
        if (!inserted) {
            delete owned;
            return Status::io_error("BlockCache: failed to insert into cache");
        }
        return Status::ok();
    }

    Status get(const BlockCacheKey &key, Handle *handle) {
        if (handle == nullptr) { return Status::invalid_argument("BlockCache: null handle"); }
        *handle = Handle();

        if (!cache_.valid()) { return Status::invalid_argument("BlockCache: no cache"); }

        Cache::Handle pin = cache_.get(make_key(key));
        if (!pin) { return Status::not_found("BlockCache: handle doesn't exist"); }

        *handle = Handle(std::move(pin), key.type);
        return Status::ok();
    }

    Status erase(const BlockCacheKey &key) {
        if (!cache_.valid()) { return Status::invalid_argument("BlockCache: no cache"); }

        cache_.erase(make_key(key));
        return Status::ok();
    }

    size_t size() const { return cache_.valid() ? cache_.total_charge() : 0; }

  private:
    std::string make_key(const BlockCacheKey &key) const {
        std::string dst;
        dst.reserve(kBlockCacheKeySize);
        key_namespace_.append_prefix(&dst);
        put_fixed_64(&dst, key.offset);
        put_fixed_64(&dst, key.table_id);
        dst.push_back(static_cast<char>(static_cast<uint8_t>(key.type)));
        return dst;
    }

    static void delete_entry(void *value) { delete static_cast<std::string *>(value); }

    CacheWrapper cache_;
    CacheKeyNamespace key_namespace_;
};

} // namespace ANCHORDB_NAMESPACE
