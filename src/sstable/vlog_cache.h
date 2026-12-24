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
#include "anchordb/status.h"
#include "cache/cache_wrapper.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

class VlogReaderCache {
  public:
    explicit VlogReaderCache(Env *env, Cache *cache) : env_(env), cache_(cache) {}

    ~VlogReaderCache() = default;

    VlogReaderCache(const VlogReaderCache &) = delete;
    VlogReaderCache &operator=(const VlogReaderCache &) = delete;

    class Handle {
      public:
        Handle() = default;

        Status read(uint64_t offset, size_t n, std::string_view *result, char *scratch) {
            RandFile *file = static_cast<RandFile *>(pin_.value());
            return file != nullptr ? file->read(offset, n, result, scratch)
                                   : Status::not_supported("VlogReaderCache: reader isn't cached");
        }

        FileHandle handle() {
            RandFile *file = static_cast<RandFile *>(pin_.value());
            return file != nullptr ? file->handle() : FileHandle();
        }

        explicit operator bool() const { return static_cast<bool>(pin_); }

      private:
        friend class VlogReaderCache;
        explicit Handle(Cache::Handle pin) : pin_(std::move(pin)) {}
        Cache::Handle pin_;
    };

    Status get(const std::string &fname, Handle *handle) {
        if (handle == nullptr) { return Status::invalid_argument("VlogReaderCache: null handle"); }
        *handle = Handle();

        if (env_ == nullptr) { return Status::invalid_argument("VlogReaderCache: null env"); }
        if (!cache_.valid()) { return Status::invalid_argument("VlogReaderCache: null cache"); }

        Cache::Handle pin = cache_.get(fname);
        if (pin) {
            *handle = Handle(std::move(pin));
            return Status::ok();
        }

        RandFile *opened = nullptr;
        Status s = env_->new_rand_file(fname, &opened);
        if (!s.is_ok()) { return s; }
        if (opened == nullptr) { return Status::io_error("VlogReaderCache: env returned null RandFile"); }

        Cache::Handle inserted = cache_.insert(fname, opened, 1, &delete_vlog_reader_entry);
        if (!inserted) {
            delete opened;
            return Status::io_error("VlogReaderCache: failed to insert into cache", fname);
        }

        *handle = Handle(std::move(inserted));
        return Status::ok();
    }

    Status erase(const std::string &fname) {
        if (env_ == nullptr) { return Status::invalid_argument("VlogReaderCache: no env"); }
        if (!cache_.valid()) { return Status::invalid_argument("VlogReaderCache: no cache"); }

        cache_.erase(fname);
        return Status::ok();
    }

    size_t size() { return cache_.total_charge(); }

  private:
    static void delete_vlog_reader_entry(void *value) { delete static_cast<RandFile *>(value); }
    Env *env_;
    CacheWrapper cache_;
};

} // namespace ANCHORDB_NAMESPACE
