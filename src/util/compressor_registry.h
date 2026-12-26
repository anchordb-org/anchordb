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
#include "anchordb/compressor.h"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace ANCHORDB_NAMESPACE {

class CompressorRegistry {
  public:
    explicit CompressorRegistry(int compression_level = 1) : compression_level_(compression_level) {
        add_builtin_(new_compressor(CompressorType::Snappy));
        add_builtin_(new_compressor(CompressorType::Zstd));
        add_builtin_(new_compressor(CompressorType::Lz4));
        add_builtin_(new_compressor(CompressorType::Zlib));
    }

    ~CompressorRegistry() = default;

    CompressorRegistry(const CompressorRegistry &) = delete;
    CompressorRegistry &operator=(const CompressorRegistry &) = delete;

    bool add(const Compressor &compressor) {
        if (!is_complete_(compressor)) { return false; }

        std::lock_guard<std::mutex> lock(mutex_);
        for (Compressor &existing : compressors_) {
            if (existing.id == compressor.id) {
                existing = compressor;
                return true;
            }
        }
        compressors_.push_back(compressor);
        return true;
    }

    bool contains(uint8_t id) const {
        if (id == 0) { return false; }

        std::lock_guard<std::mutex> lock(mutex_);
        for (const Compressor &compressor : compressors_) {
            if (compressor.id == id) { return true; }
        }
        return false;
    }

    Compressor find(uint8_t id) const {
        if (id == 0) { return Compressor{}; }

        std::lock_guard<std::mutex> lock(mutex_);
        for (const Compressor &compressor : compressors_) {
            if (compressor.id == id) { return compressor; }
        }
        return Compressor{};
    }

    size_t size() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return compressors_.size();
    }

    int compression_level() const noexcept { return compression_level_.load(std::memory_order_relaxed); }
    void set_compression_level(int level) noexcept { compression_level_.store(level, std::memory_order_relaxed); }

  private:
    static bool is_complete_(const Compressor &compressor) noexcept {
        return compressor.id != 0 && compressor.compress != nullptr && compressor.uncompress != nullptr &&
               compressor.get_uncompressed_length != nullptr;
    }

    void add_builtin_(const Compressor &compressor) {
        if (is_complete_(compressor)) { compressors_.push_back(compressor); }
    }

    mutable std::mutex mutex_;
    std::vector<Compressor> compressors_;
    std::atomic<int> compression_level_;
};

} // namespace ANCHORDB_NAMESPACE
