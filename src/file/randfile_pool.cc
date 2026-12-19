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

#include "anchordb/anchordb_namespace.h"
#include "anchordb/status.h"
#include "randfile_pool.h"
#include <string>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

namespace {
void delete_rand_file(std::string_view, void *value) { delete static_cast<RandFile *>(value); }
} // namespace

Status RandFilePool::get(const std::string &fname, Handle *handle) {
    if (handle == nullptr) { return Status::invalid_argument("RandFilePool: null handle"); }
    *handle = Handle();

    if (env_ == nullptr) { return Status::invalid_argument("RandFilePool: null env"); }
    if (!cache_.valid()) { return Status::invalid_argument("RandFilePool: no cache"); }

    Cache::Handle pin = cache_.get(fname);
    if (pin) {
        *handle = Handle(std::move(pin));
        return Status::ok();
    }

    RandFile *opened = nullptr;
    Status s = env_->new_rand_file(fname, &opened);
    if (!s.is_ok()) { return s; }
    if (opened == nullptr) { return Status::io_error("RandFilePool: env returned null RandFile", fname); }

    Cache::Handle inserted = cache_.insert(fname, opened, 1, &delete_rand_file);
    if (!inserted) {
        delete opened;
        return Status::io_error("RandFilePool: failed to insert into cache", fname);
    }

    *handle = Handle(std::move(inserted));
    return Status::ok();
}

void RandFilePool::clear() { cache_ = CacheWrapper(new_cache(cache_type_, capacity_, map_type_)); }

} // namespace ANCHORDB_NAMESPACE
