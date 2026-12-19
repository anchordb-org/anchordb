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
#include "port/port.h" // IWYU pragma: keep
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace ANCHORDB_NAMESPACE {

inline size_t round_up(size_t x, size_t y) { return ((x + y - 1) / y) * y; }
inline size_t round_down(size_t x, size_t y) { return (x / y) * y; }

inline size_t truncate_to_page_boundary(size_t page_size, size_t s) {
    s -= (s & (page_size - 1));
    assert((s % page_size) == 0);
    return s;
}

class AlignedBuffer {
  public:
    AlignedBuffer() : bufstart_(nullptr), capacity_(0), cursize_(0), alignment_(4096) {}

    explicit AlignedBuffer(size_t capacity, size_t alignment = 4096)
        : bufstart_(nullptr), capacity_(round_up(capacity, alignment)), cursize_(0), alignment_(alignment) {
        allocate();
    }

    ~AlignedBuffer() { free(); }

    AlignedBuffer(const AlignedBuffer &) = delete;
    AlignedBuffer &operator=(const AlignedBuffer &) = delete;

    AlignedBuffer(AlignedBuffer &&other) noexcept
        : bufstart_(std::exchange(other.bufstart_, nullptr)), capacity_(std::exchange(other.capacity_, 0)),
          cursize_(std::exchange(other.cursize_, 0)), alignment_(other.alignment_) {}

    AlignedBuffer &operator=(AlignedBuffer &&other) noexcept {
        if (this != &other) {
            free();
            bufstart_ = std::exchange(other.bufstart_, nullptr);
            capacity_ = std::exchange(other.capacity_, 0);
            cursize_ = std::exchange(other.cursize_, 0);
            alignment_ = other.alignment_;
        }
        return *this;
    }

    // Re-allocates buffer to fit at least `capacity` bytes. Passing 0 frees it.
    // With `copy_data` copies from `copy_offset` to `copy_len`.
    bool re_allocate(size_t capacity, bool copy_data = false, uint64_t copy_offset = 0, size_t copy_len = 0);
    size_t append(const char *src, size_t size);
    size_t read(char *dest, size_t offset, size_t read_size) const;

    unsigned char *data() const { return bufstart_; }
    unsigned char *dest() const { return bufstart_ + cursize_; }
    void size(size_t cursize) { cursize_ = cursize; }
    size_t capacity() const { return capacity_; }
    size_t current_size() const { return cursize_; }
    size_t alignment() const { return alignment_; }
    bool is_allocated() const { return bufstart_ != nullptr; }
    void clear() { cursize_ = 0; }

  private:
    unsigned char *bufstart_;
    size_t capacity_;
    size_t alignment_;
    size_t cursize_;

    void allocate();
    void free();
};

} // namespace ANCHORDB_NAMESPACE
