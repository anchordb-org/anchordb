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
#include "anchordb/compressor.h"
#include "anchordb/status.h"
#include "cache/cache_key.h"
#include "sstable/data_block.h"
#include <cassert>
#include <cstdint>
#include <string>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

class RandomAccessFileReader;

// One decompressed and parsed -Data.adb block, stored as a cache value.  The
// reader's views point into `bytes`, so an entry must never move or mutate after
// construction.  It is heap-allocated and freed only through delete_entry().
struct CachedDataBlock {
    std::string bytes;
    DataBlockReader *reader = nullptr;
};

// Caches decompressed -Data.adb blocks for one table; point lookups and
// iterators share this load path.
//
// The backing Cache is borrowed and must be non-null.  A zero-capacity cache is
// usable: it retains nothing and each pin keeps the freshly loaded block alive.
// A shared Cache may serve many BlockCaches; each instance gets a private key
// namespace, so keys never collide.
//
// The cache owns each CachedDataBlock; a caller keeps one alive by holding the
// returned pin and must not use the block after releasing it.
class BlockCache {
  public:
    // `cache` is borrowed and must outlive this object.
    explicit BlockCache(Cache *cache) : cache_(cache), key_namespace_(cache) {
        assert(cache != nullptr && "BlockCache requires a cache");
    }

    BlockCache(const BlockCache &) = delete;
    BlockCache &operator=(const BlockCache &) = delete;
    // A moved-from BlockCache is empty and gets filled by its owning reader.
    BlockCache(BlockCache &&) = default;
    BlockCache &operator=(BlockCache &&) = default;

    bool valid() const { return cache_ != nullptr; }

    // Returns the parsed block at (`block_offset`, `stored_size`), decompressing
    // with `codec` when active.  On success `*pin` keeps `*block` alive until it
    // is released or reassigned; both outputs are null on failure.
    Status get(RandomAccessFileReader *reader, uint64_t file_size, const Compressor &codec, uint64_t block_offset,
               uint32_t stored_size, Cache::Handle *pin, CachedDataBlock **block) const;

    // Size of a key built by make_key().
    static constexpr size_t kKeySize = CacheKeyNamespace::kPrefixSize + sizeof(uint64_t) + sizeof(uint32_t);

    // Returns a pin if the block is already resident, or an empty handle on a
    // miss.  Never reads or parses, so a caller can check before doing I/O.
    Cache::Handle lookup(uint64_t block_offset, uint32_t stored_size) const {
        char key[kKeySize];
        encode_key(block_offset, stored_size, key);
        return cache_->lookup(std::string_view(key, sizeof(key)));
    }

    // Publishes `block` under `key` (which must come from make_key()) and
    // returns a pin on that slot.  If a concurrent lookup already inserted the
    // key, `block` is deleted and the resident entry pinned instead.
    Cache::Handle adopt(std::string_view key, CachedDataBlock *block) const;

    // Builds a cache entry from an uncompressed block, as get() would after
    // reading it.  Returns null (setting *s) when the bytes do not parse; the
    // caller owns the result and publishes it with adopt().
    static CachedDataBlock *make_block(std::string bytes, Status *s);

    // This cache's key for the block at (`block_offset`, `stored_size`), sized
    // kKeySize.
    void make_key(uint64_t block_offset, uint32_t stored_size, char *key) const {
        encode_key(block_offset, stored_size, key);
    }

  private:
    // Cache deleter for a CachedDataBlock* value.
    static void delete_entry(std::string_view key, void *value);

    // Frees one entry, shared by the deleter and the load path.
    static void destroy_entry(CachedDataBlock *block);

    // Builds this cache's namespaced key for one block location.
    void encode_key(uint64_t block_offset, uint32_t stored_size, char *key) const;

    Cache *cache_;
    CacheKeyNamespace key_namespace_;
};

} // namespace ANCHORDB_NAMESPACE
