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
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

using CacheDeleter = void (*)(std::string_view key, void *value);

struct DeferredValue {
    CacheDeleter deleter{nullptr};
    void *value{nullptr};
    DeferredValue *next{nullptr};
};

// Metadata shared by every policy entry. The key itself lives in the tail of
// the concrete entry allocation and is referenced through `key_view`.
struct HandleBase {
    void *value{nullptr};
    CacheDeleter deleter{nullptr};
    uint32_t refs{0};
    bool in_cache{false};
    size_t charge{0};
    uint64_t hash{0};
    DeferredValue *deferred{nullptr};
    std::string_view key_view{};
    std::string_view key() const { return key_view; }
};

// Frees any values deferred while the entry was pinned.  Safe to call with an empty list.
inline void flush_deferred(HandleBase *h) {
    DeferredValue *d = h->deferred;
    while (d != nullptr) {
        DeferredValue *next = d->next;
        if (d->deleter != nullptr) { d->deleter(h->key(), d->value); }
        delete d;
        d = next;
    }
    h->deferred = nullptr;
}

// Installs a new value, preserving the previous one until it is safe to free.
inline void install_value(HandleBase *h, void *value, CacheDeleter deleter) {
    if (h->value != nullptr && h->deleter != nullptr) {
        if (h->refs > 1) {
            DeferredValue *d = new (std::nothrow) DeferredValue{h->deleter, h->value, h->deferred};
            if (d != nullptr) {
                h->deferred = d;
            } else {
                (*h->deleter)(h->key(), h->value);
            }
        } else {
            (*h->deleter)(h->key(), h->value);
        }
    }
    h->value = value;
    h->deleter = deleter;
}

// Allocates an entry with room for `key` appended after the object, then points
// its `key_view` at that tail.  Returns nullptr on overflow or allocation failure.
template <typename Entry> Entry *allocate_entry(std::string_view key) {
    if (key.size() > std::numeric_limits<size_t>::max() - sizeof(Entry)) { return nullptr; }
    void *raw = std::malloc(sizeof(Entry) + key.size());
    if (raw == nullptr) { return nullptr; }

    Entry *e = new (raw) Entry();
    char *key_bytes = static_cast<char *>(raw) + sizeof(Entry);
    if (!key.empty()) { std::memcpy(key_bytes, key.data(), key.size()); }
    e->key_view = std::string_view(key_bytes, key.size());
    return e;
}

// Releases an entry, freeing any deferred values first.
template <typename Entry> void free_entry(Entry *e) {
    flush_deferred(e);
    e->~Entry();
    std::free(e);
}

struct LruHandle : HandleBase {};

struct LirsHandle : HandleBase {
    bool is_resident{false};
    bool is_lir{false};
    bool in_stack{false};
    bool in_hir_list{false};
};

struct ClockProHandle : HandleBase {
    ClockProHandle *prev{nullptr};
    ClockProHandle *next{nullptr};
    bool is_resident{false};
    bool is_hot{false};
    bool ref_bit{false};
};

struct ArcHandle : HandleBase {
    enum class State : uint8_t { T1, T2, B1, B2 };
    State state{State::T1};
};

} // namespace ANCHORDB_NAMESPACE
