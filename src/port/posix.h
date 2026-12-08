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

#include <cstddef>
#include <cstdlib>
#include <fcntl.h>
inline int alloc_aligned(void **ptr, size_t size, size_t alignment) {
    // posix_memalign returns 0 on success, or an error code on failure
    int result = ::posix_memalign(ptr, alignment, size);

    if (result != 0) {
        *ptr = nullptr;
        return 1; // return 1 to match windows failure
    }

    return 0; // return 0 to match windows success
}
inline void free_aligned(void *ptr) { std::free(ptr); }

#ifndef HAS_IO_URING
    #define HAS_IO_URING 0
#endif

#ifndef HAS_DISPATCH_IO
    #define HAS_DISPATCH_IO 0
#endif

#ifndef HAS_FDATASYNC
    #define HAS_FDATASYNC 0
#endif

#ifndef HAS_FULLFSYNC
    #define HAVE_FULLFSYNC 0
#endif

#ifndef HAS_O_CLOEXEC
    #define HAS_O_CLOEXEC 0
#endif

#ifdef HAS_O_CLOEXEC
constexpr const int kOpenBaseFlags = O_CLOEXEC;
#else
constexpr const int kOpenBaseFlags = 0;
#endif
