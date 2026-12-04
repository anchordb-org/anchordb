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
#include "file/posix/lock_table.h"
#include "port/port.h" // IWYU pragma: keep
#include "util/thread_pool.h"
#include <bits/types/struct_timeval.h>
#include <cstdint>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>
#include <vector>

#include "anchordb/anchordb_namespace.h"

namespace ANCHORDB_NAMESPACE {

// PosixEnv is the POSIX-specific implementation of the environment abstraction.
// It provides file I/O, locking, scheduling, and timing utilities via io_uring
// and standard POSIX APIs.
class PosixEnv : public Env {
  public:
    PosixEnv();

    // Constructs a PosixEnv with |max_open_files| limiting concurrent open
    // file descriptors, |ring_entries| io_uring submission queue entries, and
    // |direct_io| selecting O_DIRECT for reads and writes.
    PosixEnv(int max_open_files, uint32_t ring_entries, bool direct_io = false);

    // Constructs a PosixEnv and reports io_uring availability through the
    // returned Status. A non-ok status (io_uring unavailable) does not mean
    // construction failed: the environment is always usable and degrades to
    // synchronous pread/pwrite. On success |*result| is never null.
    static Status create(int max_open_files, uint32_t ring_entries, bool direct_io, PosixEnv **result);

    // Describes io_uring availability for this environment: ok when a default
    // ring was created, otherwise an error explaining why I/O is synchronous.
    const Status &ring_status() const { return ring_status_; }

    // Destructs the environment, drains the background thread pool, and
    // destroys all io_uring rings (default and thread-local).
    ~PosixEnv() override;

    // Returns a thread-local io_uring ring initialized with |ring_entries_|.
    // Falls back to |default_ring_| if initialization fails, or returns
    // nullptr when io_uring is unavailable on this system. A nullptr ring
    // means callers must use synchronous POSIX I/O; O_DIRECT is still honored
    // because the I/O classes handle alignment via AlignedBuffer.
    struct io_uring *get_thread_local_ring();

    // File creation and I/O

    Status new_sequential_file_reader(const std::string &fname, SequentialFileReader **result,
                                      size_t buf_size = 0) override;
    Status new_random_access_file_reader(const std::string &filename, RandomAccessFileReader **result) override;
    Status new_writable_file_writer(const std::string &filename, WritableFileWriter **result,
                                    size_t buf_size = 0) override;
    Status new_appendable_file_writer(const std::string &filename, WritableFileWriter **result,
                                      size_t buf_size = 0) override;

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

    // Schedules |function| to run on a background thread, passing |arg|.
    void schedule(void (*function)(void *arg), void *arg) override;

    Status get_test_dir(std::string *result) override;

    Status new_logger(const std::string &filename, Logger **result) override;

    // Creates a read batcher bound to this environment's thread-local io_uring
    // ring, honoring the environment's |direct_io| setting.  Always succeeds:
    // when io_uring is unavailable the batcher transparently uses pread(2).
    Status new_read_batcher(ReadBatcher **result) override;

    // Returns this thread's batcher for this environment, creating it on first
    // use.  Readers resolve it per call, so a reader used on a different thread
    // picks up that thread's batcher instead of the opener's.
    ReadBatcher *read_batcher_for_thread() override;

    // Returns the current time in microseconds since the Unix epoch.
    uint64_t now_micros() override;

    // Sleeps for approximately |micros| microseconds.
    void sleep_for_micros(int micros) override;

  private:
    // Returns this thread's batcher for this environment, creating it on first
    // use.  It is bound to this thread's ring and, like that ring, is created
    // on first use and freed when the thread exits.  Readers only ever obtain
    // it through read_batcher_for_thread(), so they never borrow another
    // thread's batcher.
    ReadBatcher *batcher_for_thread_();

    // Configuration
    const bool direct_io_;
    const uint32_t ring_entries_;
    // Unique per instance; keys this environment's entry in each thread's
    // thread-local ring registry.
    const uint64_t env_id_;
    Status ring_status_;

    // File descriptor management
    LockTable locks_;
    Limiter fd_limiter_;

    // io_uring infrastructure. If io_uring_queue_init() fails, the ring is
    // unusable and all I/O degrades to synchronous pread/pwrite. O_DIRECT
    // still applies; the readers/writers keep buffers and offsets aligned.
    // Thread-local rings are owned by their threads (see
    // get_thread_local_ring()), so this environment does not track them.
    //
    // The shared default ring is held by pointer, not by value, so that
    // sizeof(PosixEnv) does not depend on HAS_IO_URING; a TU including this
    // header without that private macro would otherwise disagree on the class
    // size. nullptr when io_uring is unavailable or init failed.
    struct io_uring *default_ring_ = nullptr;
    bool default_ring_valid_{false};

    // Background thread pool backing schedule(). Sized to the number of
    // hardware threads, with a floor of one worker. Declared last so that it
    // is destroyed first: its workers may touch the io_uring rings above
    // while draining, so those rings must outlive the pool.
    ThreadPool pool{ThreadPool::default_thread_count()};
};

} // namespace ANCHORDB_NAMESPACE
