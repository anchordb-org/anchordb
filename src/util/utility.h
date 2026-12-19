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
#include <cstdint>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

struct KeyHash {
    std::string_view key;
    uint64_t hash;
};

const int kNumShardBits = 4;
const int kNumShards = 1 << kNumShardBits;

} // namespace ANCHORDB_NAMESPACE
