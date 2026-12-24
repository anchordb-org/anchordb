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
#include "anchordb/compressor.h"
#include <cstddef>
#include <cstdint>

namespace ANCHORDB_NAMESPACE {

// Maximum key size accepted by an SSTable data or index block and its summary
// entry.  Shared by both file formats so their limits stay in sync.
inline constexpr size_t kDefaultMaxKeySize = 16 * 1024; // 16KB

// True when `type` names a compressor this build understands.  Writers reject
// unknown ids instead of recording them in a file header.
inline bool is_valid_compressor_type(CompressorType type) noexcept {
    return static_cast<uint8_t>(type) <= static_cast<uint8_t>(CompressorType::Zlib);
}

} // namespace ANCHORDB_NAMESPACE
