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
#include "anchordb/env.h"
#include "anchordb/options.h"
#include "anchordb/status.h"
#include "cache/cache_wrapper.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace ANCHORDB_NAMESPACE {

class RandFilePool {
  public:
    explicit RandFilePool(Env *env, size_t capacity, MapType t = MapType::Swiss, CacheType cache_type = CacheType::Lru)
        : env_(env), capacity_(capacity), map_type_(t), cache_type_(cache_type),
          cache_(new_cache(cache_type, capacity, t)) {}

    ~RandFilePool() { clear(); }

    RandFilePool(const RandFilePool &pool) = delete;
    RandFilePool &operator=(const RandFilePool &pool) = delete;

    class Handle {
      public:
        Handle() = default;

        Status read(uint64_t offset, size_t n, std::string_view *result, char *scratch) {
            auto *file = static_cast<RandFile *>(pin_.value());
            return file != nullptr ? file->read(offset, n, result, scratch)
                                   : Status::not_supported("RandFilePool: file_ isn't allocated");
        }

        explicit operator bool() const { return static_cast<bool>(pin_); }

      private:
        friend class RandFilePool;
        explicit Handle(Cache::Handle pin) : pin_(std::move(pin)) {}
        Cache::Handle pin_;
    };

    Status get(const std::string &fname, Handle *handle);
    void clear();
    void erase(std::string_view fname) { cache_.erase(fname); }
    size_t size() const { return cache_.total_charge(); }

  private:
    Env *env_;
    size_t capacity_;
    MapType map_type_;
    CacheType cache_type_;
    CacheWrapper cache_;
};

} // namespace ANCHORDB_NAMESPACE
