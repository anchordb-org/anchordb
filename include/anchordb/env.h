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

#include "anchordb/export.h"
#include "anchordb/status.h"
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "anchordb/anchordb_namespace.h"

namespace ANCHORDB_NAMESPACE {

class FileLock;
class Logger;
class AlignedBuffer;
class BatchReader;
class RandFile;
class SeqFile;
class WritableFile;
class Logger;
struct ReadOp;
struct FileHandle;

// OS abstraction: every filesystem, locking, scheduling and
// timing call the engine makes goes through an Env.
//
// Obtain the platform default with env().  If nothing has been
// installed it is created on first use and owned by the library.
class ANCHORDB_EXPORT Env {
  public:
    Env() = default;

    Env(const Env &) = delete;
    Env &operator=(const Env &) = delete;

    virtual ~Env();

    // Returns the process-wide Env, creating the platform default on first
    // call.  Never null.
    static Env *env();

    // Overrides the environment returned by default_env().  Pass nullptr to
    // clear the override and fall back to the platform default.  The caller
    // retains ownership and must keep `env` alive while it is installed.
    static void set_env(Env *env);

    // Opens `fname` for sequential reading.  `buffer_size` of 0 selects a
    // sensible default.
    virtual Status new_seq_file(const std::string &fname, SeqFile **result, size_t buffer_size = 0) = 0;
    // Opens `fname` for random (positional) reading.
    virtual Status new_rand_file(const std::string &fname, RandFile **result) = 0;
    // Creates (or truncates) `fname` for buffered writing.
    virtual Status new_writable_file(const std::string &fname, WritableFile **result, size_t buffer_size = 0) = 0;
    // Opens `fname` for appending, preserving any existing contents.
    virtual Status new_appendable_file(const std::string &fname, WritableFile **result, size_t buffer_size = 0) = 0;

    // Returns whether `fname` exists.
    virtual bool file_exists(const std::string &fname) = 0;
    // Appends the names of the entries in directory `dir` to `*children`.
    virtual Status get_children(const std::string &dir, std::vector<std::string> *children) = 0;
    // Deletes the file `fname`.
    virtual Status remove_file(const std::string &fname) = 0;
    // Creates directory `dirname`.
    virtual Status create_dir(const std::string &dirname) = 0;
    // Removes the empty directory `dirname`.
    virtual Status remove_dir(const std::string &dirname) = 0;
    // Stores the size in bytes of `fname` in `*size`.
    virtual Status get_file_size(const std::string &fname, uint64_t *size) = 0;
    // Renames `src` to `target`, replacing `target` if it exists.
    virtual Status rename_file(const std::string &src, const std::string &target) = 0;
    // Truncates `fname` to exactly `size` bytes, making the change durable
    // before returning. The default reports NotSupported so an Env that cannot
    // truncate still compiles and lets the caller take a fallback path.
    virtual Status truncate_file(const std::string &fname, uint64_t size) {
        (void)fname;
        (void)size;
        return Status::not_supported("truncate_file");
    }
    // Flushes the directory's metadata (for example after a rename) so the
    // change survives a crash.  Environments without directory fsync keep the
    // default no-op implementation.
    virtual Status sync_dir(const std::string &dirname) {
        (void)dirname;
        return Status::ok();
    }

    // Acquires an exclusive lock on `fname`, storing the lock token in `*lock`.
    // The caller owns the token and releases it with unlock_file().
    virtual Status lock_file(const std::string &fname, FileLock **lock) = 0;
    // Releases a lock previously obtained from lock_file().
    virtual Status unlock_file(FileLock *lock) = 0;

    // Schedules `function(arg)` to run on a background thread.  Returns
    // immediately; the work is best-effort and may be dropped if the Env is
    // shutting down.
    virtual void schedule(void (*function)(void *arg), void *arg) = 0;
    // Returns a directory suitable for temporary test files.
    virtual Status get_test_dir(std::string *path) = 0;

    // Opens `fname` as an append-only logger, storing it in `*result`.
    virtual Status new_logger(const std::string &fname, Logger **result) = 0;

    // Creates a batcher that runs many random reads concurrently, storing it
    // in `*result`.  The caller owns the batcher; the environment keeps
    // whatever ring or resources back it.  The default reports NotSupported so
    // an Env without batching support still compiles and lets the caller fall
    // back to per-file reads.
    virtual Status new_batch_reader(BatchReader **result, size_t threads = 0) {
        (void)result;
        return Status::not_supported("new_read_batcher");
    }

    // Returns the batcher shared by all readers on the calling thread, creating
    // it on first use, or null when this Env cannot batch.  Readers resolve
    // their batcher per call through this, so a reader is never bound to the
    // batcher of the thread that opened it.  The Env owns the batcher for the
    // lifetime of the thread.
    virtual BatchReader *batch_reader_for_thread() { return nullptr; }

    // Returns the current time in microseconds since the Unix epoch.
    virtual uint64_t now_micros() = 0;
    // Sleeps for approximately `micros` microseconds.
    virtual void sleep_for_micros(int micros) = 0;
};

// Reads a file as a forward-only byte stream.
class ANCHORDB_EXPORT SeqFile {
  public:
    SeqFile() = default;
    virtual ~SeqFile();

    SeqFile(const SeqFile &) = delete;
    SeqFile &operator=(const SeqFile &) = delete;

    // Reads up to `n` bytes into `scratch` and points `*result` at them; the
    // view is valid until the next call.  `*result` may be shorter than `n` at
    // end of file.
    virtual Status read(size_t n, std::string_view *result, char *scratch) = 0;
    // Advances the read position by `n` bytes without copying.
    virtual Status skip(uint64_t n) = 0;
};

// Reads a file at arbitrary offsets.
class ANCHORDB_EXPORT RandFile {
  public:
    RandFile() = default;

    RandFile(const RandFile &) = delete;
    RandFile &operator=(const RandFile &) = delete;

    virtual ~RandFile();

    virtual FileHandle handle() = 0;

    // Reads up to `n` bytes at absolute `offset` into `scratch` and points
    // `*result` at them; the view is valid until the next call.  `*result` may
    // be shorter than `n` at end of file.
    virtual Status read(uint64_t offset, size_t n, std::string_view *result, char *scratch) = 0;
};

struct ANCHORDB_EXPORT FileHandle {
    void *ptr = nullptr;
    static FileHandle from_fd(int fd) { return {reinterpret_cast<void *>(static_cast<intptr_t>(fd))}; }
    static FileHandle from_ptr(void *ptr) { return {ptr}; }
    int as_fd() const { return static_cast<int>(reinterpret_cast<intptr_t>(ptr)); }
    void *as_ptr() const { return ptr; }
    bool is_valid() const { return ptr != nullptr; }
    void reset() { ptr = nullptr; }
    bool operator==(const FileHandle &other) const { return ptr == other.ptr; }
    bool operator!=(const FileHandle &other) const { return ptr != other.ptr; }
};

struct ANCHORDB_EXPORT ReadOp {
    FileHandle file;
    uint64_t offset = 0;
    size_t size = 0;
    char *dst = nullptr;
    Status *status = nullptr;
    size_t *bytes_read = nullptr;
    bool *done = nullptr;
};

// Executes many independent random reads as one batch so their latency
// overlaps instead of being paid serially.  Every operation
// reports its own outcome through the ReadOp it was added with, so one
// failure does not stop the others.
class ANCHORDB_EXPORT BatchReader {
  public:
    BatchReader() = default;

    BatchReader(const BatchReader &) = delete;
    BatchReader &operator=(const BatchReader &) = delete;

    virtual ~BatchReader();

    // Queues `op`, reading from the caller's already-open file/resource descriptiors and so must the operation's
    // `dst`, `status`, `bytes_read` and `done` storage.  Returns false when a
    // previous generation is still in flight (call wait() first);
    virtual bool add(const ReadOp &op) = 0;

    size_t add(std::span<const ReadOp> ops) {
        size_t queued = 0;
        for (const auto &op : ops) {
            if (!add(op)) { break; }
            ++queued;
        }
        return queued;
    }

    // Starts every queued operation without waiting for completions.  On
    // success the operations are in flight; poll()/wait() must finish them
    // before the queue is reused.
    virtual Status submit() = 0;

    // Reaps any completions available right now without blocking.  Returns true
    // when every queued operation has completed (including an empty queue).
    virtual bool poll() = 0;

    // Blocks until every queued operation has completed, then clears the queue
    // and returns the first error encountered.
    virtual Status wait() = 0;

    // submit() then wait(); clears the queue.  Returns the first error.
    virtual Status execute() = 0;
};

// Writes a file as an append-only byte stream.
class ANCHORDB_EXPORT WritableFile {
  public:
    WritableFile() = default;

    WritableFile(const WritableFile &) = delete;
    WritableFile &operator=(const WritableFile &) = delete;

    virtual ~WritableFile();

    // Appends `data`; the bytes may be buffered until flush()/sync()/close().
    virtual Status append(std::string_view data) = 0;
    // Flushes buffered data and closes the file.
    virtual Status close() = 0;
    // Flushes buffered data to the OS (not necessarily durable).
    virtual Status flush() = 0;
    // Flushes and fsyncs, making prior appends durable.
    virtual Status sync() = 0;
};

// Append-only text logger.
class ANCHORDB_EXPORT Logger {
  public:
    Logger() = default;

    Logger(const Logger &) = delete;
    Logger &operator=(const Logger &) = delete;

    virtual ~Logger();

    // Writes one formatted entry (printf-style, with `ap`) to the log file.
    virtual void Logv(const char *format, std::va_list ap) = 0;
};

// Token for an acquired file lock; the type is opaque to callers and is only
// used to pass the lock back to Env::unlock_file().
class ANCHORDB_EXPORT FileLock {
  public:
    FileLock() = default;

    FileLock(const FileLock &) = delete;
    FileLock &operator=(const FileLock &) = delete;

    virtual ~FileLock();
};

// Env decorator that forwards every call to a target Env.  Subclass it and
// override only the methods you need, e.g. to intercept file creation in a
// test; all other calls keep their default behavior.
class ANCHORDB_EXPORT EnvWrapper : public Env {
  public:
    // Wraps `t`; all calls are delegated to it.  `t` must outlive the wrapper.
    explicit EnvWrapper(Env *t) : target_(t) {}
    virtual ~EnvWrapper();

    // Returns the wrapped Env.
    Env *target() const { return target_; }

    // The rest of the class forwards every Env method to target().
    Status new_seq_file(const std::string &f, SeqFile **r, size_t buffer_size = 0) override {
        return target_->new_seq_file(f, r, buffer_size);
    }
    Status new_rand_file(const std::string &f, RandFile **r) override { return target_->new_rand_file(f, r); }
    Status new_writable_file(const std::string &f, WritableFile **r, size_t buffer_size = 0) override {
        return target_->new_writable_file(f, r, buffer_size);
    }
    Status new_appendable_file(const std::string &f, WritableFile **r, size_t buffer_size = 0) override {
        return target_->new_appendable_file(f, r, buffer_size);
    }
    bool file_exists(const std::string &f) override { return target_->file_exists(f); }
    Status get_children(const std::string &dir, std::vector<std::string> *r) override {
        return target_->get_children(dir, r);
    }
    Status remove_file(const std::string &f) override { return target_->remove_file(f); }
    Status create_dir(const std::string &d) override { return target_->create_dir(d); }
    Status remove_dir(const std::string &d) override { return target_->remove_dir(d); }
    Status get_file_size(const std::string &f, uint64_t *s) override { return target_->get_file_size(f, s); }
    Status rename_file(const std::string &s, const std::string &t) override { return target_->rename_file(s, t); }
    Status truncate_file(const std::string &f, uint64_t size) override { return target_->truncate_file(f, size); }
    Status sync_dir(const std::string &d) override { return target_->sync_dir(d); }
    Status lock_file(const std::string &f, FileLock **l) override { return target_->lock_file(f, l); }
    Status unlock_file(FileLock *l) override { return target_->unlock_file(l); }
    void schedule(void (*f)(void *), void *a) override { return target_->schedule(f, a); }
    Status get_test_dir(std::string *path) override { return target_->get_test_dir(path); }
    Status new_logger(const std::string &fname, Logger **result) override { return target_->new_logger(fname, result); }
    Status new_batch_reader(BatchReader **r, size_t t = 0) override { return target_->new_batch_reader(r, t); }
    BatchReader *batch_reader_for_thread() override { return target_->batch_reader_for_thread(); }
    uint64_t now_micros() override { return target_->now_micros(); }
    void sleep_for_micros(int micros) override { target_->sleep_for_micros(micros); }

  private:
    Env *target_;
};

} // namespace ANCHORDB_NAMESPACE
