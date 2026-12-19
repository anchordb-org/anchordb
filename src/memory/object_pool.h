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
#include "port/posix.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>
#include <vector>

namespace ANCHORDB_NAMESPACE {

static constexpr size_t kDefaultSlotsPerChunk = 64;

template <typename T> class ObjectPool {
  public:
    explicit ObjectPool(size_t slots_per_chunk = kDefaultSlotsPerChunk)
        : slots_per_chunk_(std::max<size_t>(1, slots_per_chunk)) {
        append_chunk_();
    }

    ~ObjectPool() {
        for (size_t i = 0; i < chunks_.size(); ++i) { free_aligned(reinterpret_cast<void *>(chunks_[i].raw)); }
    }

    ObjectPool(const ObjectPool &) = delete;
    ObjectPool &operator=(const ObjectPool &) = delete;

    ObjectPool(ObjectPool &&other) noexcept {
        slots_per_chunk_ = other.slots_per_chunk_;
        chunks_ = std::move(other.chunks_);
        free_head_ = std::exchange(other.free_head_, nullptr);
        size_ = std::exchange(other.size_, 0);
        capacity_ = std::exchange(other.capacity_, 0);
    }

    ObjectPool &operator=(ObjectPool &&other) noexcept {
        if (this != &other) {
            for (size_t i = 0; i < chunks_.size(); ++i) { free_aligned(reinterpret_cast<void *>(chunks_[i].raw)); }

            slots_per_chunk_ = other.slots_per_chunk_;
            chunks_ = std::move(other.chunks_);
            free_head_ = std::exchange(other.free_head_, nullptr);
            size_ = std::exchange(other.size_, 0);
            capacity_ = std::exchange(other.capacity_, 0);
        }
        return *this;
    }

    T *allocate() {
        Slot *slot = nullptr;
        if (free_head_ == nullptr) { append_chunk_(); }
        if (free_head_ == nullptr) return nullptr;
        slot = free_head_;
        free_head_ = slot->next;
        ++size_;
        return reinterpret_cast<T *>(slot);
    }

    void deallocate(T *ptr) noexcept {
        if (ptr == nullptr) return;

        if (owns(ptr)) {
            Slot *slot = reinterpret_cast<Slot *>(ptr);
            slot->next = free_head_;
            free_head_ = slot;
            --size_;
        }
    }

    template <typename... Args> T *construct(Args &&...args) noexcept(std::is_nothrow_constructible_v<T, Args...>) {
        T *mem = allocate();
        if (mem == nullptr) return nullptr;
        return new (mem) T(std::forward<Args>(args)...);
    }

    void destroy(T *ptr) noexcept {
        if (ptr == nullptr) return;
        ptr->~T();
        deallocate(ptr);
    }

    bool owns(const T *ptr) const noexcept {
        if (ptr == nullptr) return false;
        const std::uintptr_t addr = reinterpret_cast<std::uintptr_t>(ptr);
        for (size_t i = 0; i < chunks_.size(); ++i) {
            const std::uintptr_t begin = reinterpret_cast<std::uintptr_t>(chunks_[i].raw);
            const std::uintptr_t end = begin + chunks_[i].bytes;
            if (addr >= begin && addr < end) { return true; }
        }
        return false;
    }

    size_t size() { return size_; }
    size_t capacity() { return capacity_; }

  private:
    static constexpr size_t kSlotAlignment = alignof(T) > alignof(void *) ? alignof(T) : alignof(void *);
    static constexpr size_t kMinSlotSize = sizeof(T) > sizeof(void *) ? sizeof(T) : sizeof(void *);
    static constexpr size_t kStride = ((kMinSlotSize + kSlotAlignment - 1) / kSlotAlignment) * kSlotAlignment;

    struct Slot {
        Slot *next;
    };

    struct Chunk {
        unsigned char *raw = nullptr;
        size_t bytes = 0;
    };

    void append_chunk_() {
        size_t total_bytes = kStride * slots_per_chunk_;
        void *raw_ = nullptr;
        if (alloc_aligned(&raw_, total_bytes, kSlotAlignment) == 0) {
            chunks_.push_back(Chunk{raw_, total_bytes});
            capacity_ += slots_per_chunk_;

            unsigned char *raw = reinterpret_cast<unsigned char *>(raw_);
            for (size_t i = slots_per_chunk_; i > 0; --i) {
                Slot *slot = reinterpret_cast<Slot *>(raw + ((i - 1) * kStride));
                slot->next = free_head_;
                free_head_ = slot;
            }
        }
    }

    size_t slots_per_chunk_ = kDefaultSlotsPerChunk;
    std::vector<Chunk> chunks_;
    Slot *free_head_ = nullptr;
    size_t size_ = 0;
    size_t capacity_ = 0;
};

} // namespace ANCHORDB_NAMESPACE
