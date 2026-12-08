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

#include "anchordb/env.h"
#include "anchordb/status.h"
#include "file/limiter.h"
#include "file/lock_table.h"
#include "file/util.h"
#include "port/port.h" // IWYU pragma: keep
#include "util/thread_pool.h"
#include <cstddef>
#include <cstdint>
#include <dirent.h>
#include <fcntl.h>
#include <functional>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>
#include <vector>

#include "anchordb/anchordb_namespace.h"

struct io_uring;

namespace ANCHORDB_NAMESPACE {

// PosixEnv is the POSIX-specific implementation of the environment abstraction.
class PosixEnv : public Env {
  public:
    PosixEnv();

    PosixEnv(int max_open_files, uint32_t ring_entries, bool direct_io = false,
             size_t io_alignment = kDirectIoAlignment);

    static Status create(int max_open_files, uint32_t ring_entries, bool direct_io, size_t io_alignment,
                         PosixEnv **result);

    const Status &ring_status() const { return ring_status_; }

    ~PosixEnv() override;

    struct io_uring *get_thread_local_ring();

    Status new_seq_file(const std::string &fname, SeqFile **result, size_t buf_size = 0) override;
    Status new_rand_file(const std::string &filename, RandFile **result) override;
    Status new_writable_file(const std::string &filename, WritableFile **result, size_t buf_size = 0) override;
    Status new_appendable_file(const std::string &filename, WritableFile **result, size_t buf_size = 0) override;
    Status new_batch_reader(BatchReader **result, size_t threads = 0) override;

    bool file_exists(const std::string &filename) override;
    Status get_children(const std::string &dir_path, std::vector<std::string> *result) override;
    Status remove_file(const std::string &filename) override;
    Status create_dir(const std::string &dir_name) override;
    Status remove_dir(const std::string &dir_name) override;
    Status get_file_size(const std::string &filename, uint64_t *size) override;
    Status rename_file(const std::string &from, const std::string &to) override;
    Status truncate_file(const std::string &filename, uint64_t size) override;
    Status sync_dir(const std::string &dirname) override;
    Status lock_file(const std::string &filename, FileLock **lock) override;
    Status unlock_file(FileLock *posix_file_lock) override;
    Status get_test_dir(std::string *result) override;

    void schedule(void (*function)(void *arg), void *arg) override;
    void schedule(std::function<void()>);

    Status new_logger(const std::string &filename, Logger **result) override;
    BatchReader *batch_reader_for_thread() override;

    uint64_t now_micros() override;
    void sleep_for_micros(int micros) override;

  private:
    BatchReader *batcher_for_thread_();

    const bool direct_io_;
    const size_t io_alignment_;
    const uint32_t ring_entries_;

    const uint64_t env_id_;
    Status ring_status_;

    LockTable locks_;
    Limiter fd_limiter_;

    struct io_uring *default_ring_ = nullptr;
    bool default_ring_valid_{false};

    ThreadPool pool{ThreadPool::default_thread_count()};
};

} // namespace ANCHORDB_NAMESPACE
