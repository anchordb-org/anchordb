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

#include "aligned_buffer.h"
#include "anchordb/anchordb_namespace.h"
#include <algorithm>
#include <cstddef>

namespace ANCHORDB_NAMESPACE {

bool AlignedBuffer::re_allocate(size_t capacity, bool copy_data, uint64_t copy_offset, size_t copy_len) {
    assert(alignment_ > 0);
    assert((alignment_ & (alignment_ - 1)) == 0);

    size_t kept = 0;
    if (copy_data) {
        if (copy_offset > cursize_) { return false; }
        const size_t available = cursize_ - static_cast<size_t>(copy_offset);
        kept = copy_len > 0 ? std::min(copy_len, available) : available;
    }

    const size_t new_capacity = round_up(capacity, alignment_);
    if (new_capacity == capacity_) {
        if (copy_data) {
            if (kept > 0) { std::memmove(bufstart_, bufstart_ + copy_offset, kept); }
            cursize_ = kept;
        }
        return true;
    }
    if (new_capacity == 0) {
        free();
        return true;
    }

    void *raw_ = nullptr;
    if (alloc_aligned(&raw_, new_capacity, alignment_) != 0) { return false; }
    unsigned char *new_bufstart = static_cast<unsigned char *>(raw_);

    if (copy_data) {
        kept = std::min(kept, new_capacity);
        if (kept > 0) { std::memcpy(new_bufstart, bufstart_ + copy_offset, kept); }
        cursize_ = kept;
    } else {
        cursize_ = 0;
    }

    if (bufstart_ != nullptr) { free_aligned(bufstart_); }
    bufstart_ = new_bufstart;
    capacity_ = new_capacity;
    return true;
}

size_t AlignedBuffer::append(const char *src, size_t size) {
    size_t remaining = capacity_ - cursize_;
    size_t to_copy = std::min(size, remaining);

    if (to_copy > 0) {
        std::memcpy(bufstart_ + cursize_, src, to_copy);
        cursize_ += to_copy;
    }
    return to_copy;
}

size_t AlignedBuffer::read(char *dest, size_t offset, size_t read_size) const {
    assert(offset < cursize_);

    size_t to_read = 0;
    if (offset < cursize_) { to_read = std::min(cursize_ - offset, read_size); }
    if (to_read > 0) { memcpy(dest, bufstart_ + offset, to_read); }
    return to_read;
}

void AlignedBuffer::allocate() {
    assert(capacity_ != 0);
    assert(alignment_ > 0);
    assert((alignment_ & (alignment_ - 1)) == 0);

    void *raw_ = nullptr;
    if (alloc_aligned(&raw_, capacity_, alignment_) != 0) {
        bufstart_ = nullptr;
        capacity_ = 0;
        return;
    }
    bufstart_ = static_cast<unsigned char *>(raw_);
}

void AlignedBuffer::free() {
    if (bufstart_) {
        free_aligned(bufstart_);
        bufstart_ = nullptr;
    }
    capacity_ = 0;
    cursize_ = 0;
}

} // namespace ANCHORDB_NAMESPACE
