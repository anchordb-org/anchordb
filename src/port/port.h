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

#ifdef _WIN32
    #include "win.h" // IWYU pragma: keep
#else
    #include "posix.h" // IWYU pragma: keep
#endif

#include "stdcxx.h" // IWYU pragma: keep
#include "thread.h" // IWYU pragma: keep

#ifndef HAS_SNAPPY
    #define HAS_SNAPPY 0
#endif

#ifndef HAS_ZSTD
    #define HAS_ZSTD 0
#endif

#ifndef HAS_LZ4
    #define HAS_LZ4 0
#endif

#ifndef HAS_ZLIB
    #define HAS_ZLIB 0
#endif

#ifndef HAS_TCMALLOC
    #define HAS_TCMALLOC 0
#endif

#ifndef HAS_MIMALLOC
    #define HAS_MIMALLOC 0
#endif
