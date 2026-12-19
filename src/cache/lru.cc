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

#include "lru.h"
#include "anchordb/anchordb_namespace.h"
#include "sharded_cache.h"
#include "util/utility.h"

namespace ANCHORDB_NAMESPACE {

LruHandle *LRUCache::insert(KeyHash hkey, void *value, size_t charge, CacheDeleter deleter) {
    std::lock_guard<std::mutex> lock(mutex_);
    LruHandle *e = allocate_entry<LruHandle>(hkey.key);
    if (e == nullptr) { return nullptr; }

    e->value = value;
    e->deleter = deleter;
    e->charge = charge;
    e->hash = hkey.hash;
    e->in_cache = false;
    e->refs = 1; // for the returned handle

    if (capacity_ > 0) {
        e->refs++; // for the cache's reference
        e->in_cache = true;
        usage_ += charge;

        LruHandle *old = entries_.remove(KeyHash{e->key(), e->hash});
        finish_erase(old);

        in_use_.push_front(KeyHash{e->key(), e->hash}, e);
        entries_.insert(KeyHash{e->key(), e->hash}, e);
    }

    while (usage_ > capacity_ && !lru_.is_empty()) {
        LruHandle *old = lru_.back();
        assert(old->refs == 1);
        entries_.remove(KeyHash{old->key(), old->hash});
        bool erased = finish_erase(old);
        if (!erased) { assert(erased); }
    }

    return e;
}

LruHandle *LRUCache::get(KeyHash hkey) {
    std::lock_guard<std::mutex> lock(mutex_);
    LruHandle *e = entries_.get(hkey);
    if (e != nullptr) { ref(e); }
    return e;
}

void LRUCache::release(LruHandle *handle) {
    std::lock_guard<std::mutex> lock(mutex_);
    unref(handle);
}

void LRUCache::erase(KeyHash hkey) {
    std::lock_guard<std::mutex> lock(mutex_);
    LruHandle *e = entries_.remove(hkey);
    finish_erase(e);
}

void LRUCache::prune() {
    std::lock_guard<std::mutex> lock(mutex_);
    while (!lru_.is_empty()) {
        LruHandle *e = lru_.back();
        assert(e->refs == 1);
        entries_.remove(KeyHash{e->key(), e->hash});
        bool erased = finish_erase(e);
        if (!erased) assert(erased);
    }
}

void LRUCache::ref(LruHandle *e) {
    if (e->refs == 1 && e->in_cache) {
        lru_.remove(KeyHash{e->key(), e->hash});
        in_use_.push_front(KeyHash{e->key(), e->hash}, e);
    }
    e->refs++;
}

void LRUCache::unref(LruHandle *e) {
    assert(e->refs > 0);
    e->refs--;
    if (e->refs == 0) {
        assert(!e->in_cache);
        (*e->deleter)(e->key(), e->value);
        free_entry(e);
    } else if (e->in_cache && e->refs == 1) {
        in_use_.remove(KeyHash{e->key(), e->hash});
        lru_.push_front(KeyHash{e->key(), e->hash}, e);
    }
}

bool LRUCache::finish_erase(LruHandle *e) {
    if (e != nullptr) {
        assert(e->in_cache);
        KeyHash k{e->key(), e->hash};
        if (lru_.contains(k)) {
            lru_.remove(k);
        } else {
            in_use_.remove(k);
        }
        e->in_cache = false;
        usage_ -= e->charge;
        unref(e);
    }
    return e != nullptr;
}

Cache *new_lru_cache(size_t capacity, MapType mt) { return new ShardedCache<LRUCache, LruHandle>(capacity, mt); }

} // namespace ANCHORDB_NAMESPACE
