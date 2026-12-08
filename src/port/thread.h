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

// Native thread primitives used by ThreadPool.
// std::thread throws error upon failure which causes to partial thread pool creation
// this wrapper returns the error so that caller can gracefully degrade.

#if defined(_WIN32)
    #include <process.h>
    #include <windows.h>
#else
    #include <pthread.h>
#endif

#if defined(_WIN32)

using ThreadHandle = HANDLE;
using ThreadEntry = unsigned(__stdcall *)(void *);

inline bool thread_create(ThreadHandle &handle, ThreadEntry entry, void *arg) {
    handle = reinterpret_cast<HANDLE>(::_beginthreadex(nullptr, 0, entry, arg, 0, nullptr));
    if (handle == nullptr) { return false; }
    return true;
}

inline void thread_join(ThreadHandle &handle) {
    if (handle != nullptr) {
        ::WaitForSingleObject(handle, INFINITE);
        ::CloseHandle(handle);
        handle = nullptr;
    }
}

#else

using ThreadHandle = pthread_t;
using ThreadEntry = void *(*)(void *);

inline bool thread_create(ThreadHandle &handle, ThreadEntry entry, void *arg) {
    if (::pthread_create(&handle, nullptr, entry, arg) != 0) {
        handle = {};
        return false;
    }
    return true;
}

inline void thread_join(ThreadHandle &handle) {
    ::pthread_join(handle, nullptr);
    handle = {};
}

#endif
