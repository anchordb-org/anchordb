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

#include "env/win.h"
#include "anchordb/env.h"
#include "anchordb/status.h"
#include "env/env_default.h"
#include "file/lock_table.h"
#include "file/util.h"
#include "file/win/batch_reader.h"
#include "file/win/lock_table.h"
#include "file/win/rand_file.h"
#include "file/win/seq_file.h"
#include "file/win/writable_file.h"
#include "util/aligned_buffer.h"
#include "util/win_logger.h"
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <io.h>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>
#include <windows.h>

#include "anchordb/anchordb_namespace.h"

namespace ANCHORDB_NAMESPACE {

namespace {

std::atomic<uint64_t> g_next_env_id{1};

uint64_t next_env_id() { return g_next_env_id.fetch_add(1, std::memory_order_relaxed); }

DWORD open_attributes(bool direct_io) { return FILE_ATTRIBUTE_NORMAL | (direct_io ? FILE_FLAG_NO_BUFFERING : 0); }

HANDLE open_read_handle(const std::string &filename, bool direct_io) {
    return ::CreateFileA(filename.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         nullptr, OPEN_EXISTING, open_attributes(direct_io), nullptr);
}

HANDLE open_write_handle(const std::string &filename, DWORD disposition, bool direct_io) {
    const DWORD access = GENERIC_WRITE | (direct_io ? GENERIC_READ : 0);
    return ::CreateFileA(filename.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         disposition, open_attributes(direct_io), nullptr);
}

Status handle_file_size(HANDLE handle, const std::string &filename, uint64_t *size) {
    LARGE_INTEGER value;
    if (!::GetFileSizeEx(handle, &value)) { return win_error(filename, ::GetLastError()); }
    *size = static_cast<uint64_t>(value.QuadPart);
    return Status::ok();
}

std::string children_pattern(const std::string &dir_path) {
    if (dir_path.empty()) { return "*"; }
    const char last = dir_path.back();
    return (last == '\\' || last == '/') ? dir_path + "*" : dir_path + "\\*";
}

} // namespace

namespace detail {

Env *create_default_env() { return new WinEnv(); }

} // namespace detail

WinEnv::WinEnv() : WinEnv(1024, false, kDirectIoAlignment) {}

WinEnv::WinEnv(int max_open_files, bool direct_io, size_t io_alignment)
    : direct_io_(direct_io), io_alignment_(io_alignment), env_id_(next_env_id()), fd_limiter_(max_open_files) {
#if HAS_IOCP
    iocp_ = ::CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 0);
    if (iocp_ == nullptr) {
        iocp_status_ = win_error("CreateIoCompletionPort", ::GetLastError());
    } else {
        iocp_status_ = Status::ok();
    }
#else
    iocp_status_ = Status::not_supported("IOCP support not compiled in");
#endif
}

Status WinEnv::create(int max_open_files, bool direct_io, size_t io_alignment, WinEnv **result) {
    if (result == nullptr) { return Status::invalid_argument("WinEnv::create: result is null"); }
    WinEnv *env = new WinEnv(max_open_files, direct_io, io_alignment);
    *result = env;
    return env->iocp_status();
}

WinEnv::~WinEnv() {
    pool.shutdown();

    if (iocp_ != nullptr && iocp_ != INVALID_HANDLE_VALUE) { ::CloseHandle(iocp_); }
    iocp_ = nullptr;
}

Status WinEnv::new_seq_file(const std::string &filename, SeqFile **result, size_t buffer_size) {
    const HANDLE handle = open_read_handle(filename, direct_io_);
    if (handle == INVALID_HANDLE_VALUE) { return win_error(filename, ::GetLastError()); }

    const size_t buf_size = (buffer_size != 0) ? buffer_size : kSeqFileBufferSize;
    AlignedBuffer buf(buf_size, io_alignment_);
    *result = new WindowsSeqFile(filename, handle, &buf, direct_io_);

    return Status::ok();
}

Status WinEnv::new_rand_file(const std::string &filename, RandFile **result) {
    HANDLE handle = INVALID_HANDLE_VALUE;

    if (fd_limiter_.acquire()) {
        handle = open_read_handle(filename, direct_io_);
        if (handle == INVALID_HANDLE_VALUE) {
            const DWORD err = ::GetLastError();
            fd_limiter_.release();
            return win_error(filename, err);
        }
    }

    *result = new WindowsRandFile(filename, handle, &fd_limiter_, this, direct_io_, io_alignment_);
    return Status::ok();
}

Status WinEnv::new_writable_file(const std::string &filename, WritableFile **result, size_t buffer_size) {
    const HANDLE handle = open_write_handle(filename, CREATE_ALWAYS, direct_io_);
    if (handle == INVALID_HANDLE_VALUE) { return win_error(filename, ::GetLastError()); }

    const size_t buf_size = (buffer_size != 0) ? buffer_size : kWritableFileBufferSize;
    AlignedBuffer buf(buf_size, io_alignment_);
    *result = new WindowsWritableFile(filename, handle, &buf, direct_io_);

    return Status::ok();
}

Status WinEnv::new_appendable_file(const std::string &filename, WritableFile **result, size_t buffer_size) {
    const HANDLE handle = open_write_handle(filename, OPEN_ALWAYS, direct_io_);
    if (handle == INVALID_HANDLE_VALUE) { return win_error(filename, ::GetLastError()); }

    const size_t buf_size = (buffer_size != 0) ? buffer_size : kWritableFileBufferSize;
    AlignedBuffer buf(buf_size, io_alignment_);

    uint64_t file_size = 0;
    Status s = handle_file_size(handle, filename, &file_size);
    if (!s.is_ok()) {
        ::CloseHandle(handle);
        return s;
    }

    *result = new WindowsWritableFile(filename, handle, &buf, direct_io_, file_size);
    return Status::ok();
}

Status WinEnv::new_batch_reader(BatchReader **result, size_t threads) {
    *result = new WindowsBatchReader(iocp_, direct_io_, threads);
    return Status::ok();
}

BatchReader *WinEnv::batch_reader_for_thread() { return batcher_for_thread_(); }

BatchReader *WinEnv::batcher_for_thread_() {
    thread_local std::unordered_map<uint64_t, std::unique_ptr<BatchReader>> batchers;

    auto it = batchers.find(env_id_);
    if (it != batchers.end()) { return it->second.get(); }

    std::unique_ptr<WindowsBatchReader> batcher(new WindowsBatchReader(iocp_, direct_io_));
    BatchReader *const raw = batcher.get();
    batchers.emplace(env_id_, std::move(batcher));
    return raw;
}

bool WinEnv::file_exists(const std::string &filename) {
    return ::GetFileAttributesA(filename.c_str()) != INVALID_FILE_ATTRIBUTES;
}

Status WinEnv::get_children(const std::string &dir_path, std::vector<std::string> *result) {
    result->clear();

    WIN32_FIND_DATAA entry;
    const std::string pattern = children_pattern(dir_path);
    HANDLE find = ::FindFirstFileA(pattern.c_str(), &entry);
    if (find == INVALID_HANDLE_VALUE) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_FILE_NOT_FOUND) { return Status::ok(); }
        return win_error(dir_path, err);
    }

    do {
        std::string_view name(entry.cFileName);
        if (name != "." && name != "..") { result->emplace_back(name); }
    } while (::FindNextFileA(find, &entry));

    const DWORD err = ::GetLastError();
    ::FindClose(find);
    if (err != ERROR_NO_MORE_FILES) { return win_error(dir_path, err); }

    return Status::ok();
}

Status WinEnv::remove_file(const std::string &filename) {
    if (!::DeleteFileA(filename.c_str())) { return win_error(filename, ::GetLastError()); }
    return Status::ok();
}

Status WinEnv::create_dir(const std::string &dir_name) {
    if (!::CreateDirectoryA(dir_name.c_str(), nullptr)) { return win_error(dir_name, ::GetLastError()); }
    return Status::ok();
}

Status WinEnv::remove_dir(const std::string &dir_name) {
    if (!::RemoveDirectoryA(dir_name.c_str())) { return win_error(dir_name, ::GetLastError()); }
    return Status::ok();
}

Status WinEnv::get_file_size(const std::string &filename, uint64_t *size) {
    WIN32_FILE_ATTRIBUTE_DATA attributes;
    if (!::GetFileAttributesExA(filename.c_str(), GetFileExInfoStandard, &attributes)) {
        *size = 0;
        return win_error(filename, ::GetLastError());
    }

    *size = (static_cast<uint64_t>(attributes.nFileSizeHigh) << 32) | attributes.nFileSizeLow;
    return Status::ok();
}

Status WinEnv::rename_file(const std::string &from, const std::string &to) {
    if (!::MoveFileExA(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        return win_error(from, ::GetLastError());
    }
    return Status::ok();
}

Status WinEnv::truncate_file(const std::string &filename, uint64_t size) {
    const HANDLE handle =
        ::CreateFileA(filename.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) { return win_error(filename, ::GetLastError()); }

    LARGE_INTEGER target;
    target.QuadPart = static_cast<LONGLONG>(size);

    Status s = Status::ok();
    if (!::SetFilePointerEx(handle, target, nullptr, FILE_BEGIN)) {
        s = win_error(filename, ::GetLastError());
    } else if (!::SetEndOfFile(handle)) {
        s = win_error(filename, ::GetLastError());
    } else if (!::FlushFileBuffers(handle)) {
        s = win_error(filename, ::GetLastError());
    }

    if (!::CloseHandle(handle) && s.is_ok()) { s = win_error(filename, ::GetLastError()); }
    return s;
}

Status WinEnv::sync_dir(const std::string &dirname) {
    const HANDLE handle =
        ::CreateFileA(dirname.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                      OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_ACCESS_DENIED) { return Status::ok(); }
        return win_error(dirname, err);
    }

    Status s = Status::ok();
    if (!::FlushFileBuffers(handle)) {
        const DWORD err = ::GetLastError();
        if (err != ERROR_ACCESS_DENIED) { s = win_error(dirname, err); }
    }

    ::CloseHandle(handle);
    return s;
}

Status WinEnv::lock_file(const std::string &filename, FileLock **lock) {
    *lock = nullptr;

    const HANDLE handle =
        ::CreateFileA(filename.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                      OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) { return win_error(filename, ::GetLastError()); }

    if (!locks_.insert(filename)) {
        ::CloseHandle(handle);
        return Status::io_error("lock " + filename, "already held by process");
    }

    if (lock_or_unlock(handle, true) == -1) {
        const DWORD err = ::GetLastError();
        ::CloseHandle(handle);
        locks_.remove(filename);
        return win_error("lock " + filename, err);
    }

    *lock = new WindowsFileLock(handle, filename);
    return Status::ok();
}

Status WinEnv::unlock_file(FileLock *lock) {
    WindowsFileLock *win_file_lock = static_cast<WindowsFileLock *>(lock);
    if (lock_or_unlock(win_file_lock->handle(), false) == -1) {
        return win_error("unlock " + win_file_lock->filename(), ::GetLastError());
    }

    locks_.remove(win_file_lock->filename());
    ::CloseHandle(win_file_lock->handle());
    delete win_file_lock;
    return Status::ok();
}

void WinEnv::schedule(void (*function)(void *arg), void *arg) { pool.enqueue(function, arg); }

Status WinEnv::get_test_dir(std::string *result) {
    const char *dir = std::getenv("TEST_TMPDIR");
    if (dir != nullptr && dir[0] != '\0') {
        *result = dir;
    } else {
        char buffer[MAX_PATH];
        const DWORD length = ::GetTempPathA(MAX_PATH, buffer);
        const std::string base = (length > 0 && length < MAX_PATH) ? std::string(buffer, length) : std::string();
        *result = base + "anchordbtest-" + std::to_string(::GetCurrentProcessId());
    }

    // The CreateDir status is ignored because the directory may already exist.
    create_dir(*result);

    return Status::ok();
}

Status WinEnv::new_logger(const std::string &filename, Logger **result) {
    const HANDLE handle =
        ::CreateFileA(filename.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                      OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        *result = nullptr;
        return win_error(filename, ::GetLastError());
    }

    const int fd = ::_open_osfhandle(reinterpret_cast<intptr_t>(handle), _O_APPEND | _O_WRONLY);
    if (fd == -1) {
        ::CloseHandle(handle);
        *result = nullptr;
        return Status::io_error(filename, std::strerror(errno));
    }

    std::FILE *fp = ::_fdopen(fd, "a");
    if (fp == nullptr) {
        const int err = errno;
        ::_close(fd);
        *result = nullptr;
        return Status::io_error(filename, std::strerror(err));
    }

    *result = new WinLogger(fp);
    return Status::ok();
}

uint64_t WinEnv::now_micros() {
    FILETIME file_time;
    ::GetSystemTimePreciseAsFileTime(&file_time);

    ULARGE_INTEGER ticks;
    ticks.LowPart = file_time.dwLowDateTime;
    ticks.HighPart = file_time.dwHighDateTime;

    constexpr uint64_t kEpochOffset = 116444736000000000ULL;
    return (ticks.QuadPart - kEpochOffset) / 10;
}

void WinEnv::sleep_for_micros(int micros) { std::this_thread::sleep_for(std::chrono::microseconds(micros)); }

} // namespace ANCHORDB_NAMESPACE
