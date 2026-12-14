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
#include <cstdint>

namespace ANCHORDB_NAMESPACE {

inline constexpr uint32_t kSnappyCompressorID = 0x1001;
inline constexpr uint32_t kZstdCompressorID = 0x2001;
inline constexpr uint32_t kLz4CompressorID = 0x3001;
inline constexpr uint32_t kZlibCompressorID = 0x4001;

}; // namespace ANCHORDB_NAMESPACE
