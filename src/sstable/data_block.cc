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

#include "data_block.h"
#include "anchordb/anchordb_namespace.h"
#include "util/coding.h"
#include "util/crc32.h"
#include <string_view>

namespace ANCHORDB_NAMESPACE {

bool DataBlockBuilder::add(std::string_view key, std::string_view value) {
    if (sealed_) { return false; }
    if (key.size() > max_key_size_ || key.size() > UINT16_MAX || value.size() > UINT32_MAX) { return false; }

    const size_t required = sizeof(uint16_t) + key.size() + sizeof(uint32_t) + value.size();
    if (offset_ > payload_capacity_ || required > payload_capacity_ - offset_) {
        sealed_ = true;
        return false;
    }

    last_entry_offset = offset_;
    encode_fixed_16(buffer_.data() + offset_, static_cast<uint16_t>(key.size()));
    offset_ += sizeof(uint16_t);
    if (!key.empty()) {
        std::memcpy(buffer_.data() + offset_, key.data(), key.size());
        offset_ += key.size();
    }
    encode_fixed_32(buffer_.data() + offset_, static_cast<uint32_t>(value.size()));
    offset_ += sizeof(uint32_t);
    if (!value.empty()) {
        std::memcpy(buffer_.data() + offset_, value.data(), value.size());
        offset_ += value.size();
    }
    ++entry_count_;
    return true;
}

std::string_view DataBlockBuilder::finish() {
    if (finished_) { return std::string_view(block_); }
    sealed_ = true;
    finished_ = true;
    compressor_id_ = 0;
    compressed_buffer_.clear();

    if (compressor_.id != 0 && compressor_.compress != nullptr && offset_ != 0) {
        int *level = compression_level_ != nullptr ? compression_level_ : &default_compression_level_;
        if (compressor_.compress(buffer_.data(), offset_, &compressed_buffer_, level)) {
            compressor_id_ = compressor_.id;
        }
    }

    const bool compressed = compressor_id_ != 0;
    const std::string_view payload =
        compressed ? std::string_view(compressed_buffer_) : std::string_view(buffer_.data(), offset_);

    block_.resize(kDataBlockHeaderSize + payload.size());
    char *header = block_.data();
    encode_fixed_32(header + sizeof(uint32_t), compressor_id_);
    encode_fixed_32(header + 2 * sizeof(uint32_t), static_cast<uint32_t>(offset_));
    encode_fixed_32(header + 3 * sizeof(uint32_t), static_cast<uint32_t>(entry_count_));
    if (!payload.empty()) { std::memcpy(header + kDataBlockHeaderSize, payload.data(), payload.size()); }

    const uint32_t crc = mask(value(header + sizeof(uint32_t), block_.size() - sizeof(uint32_t)));
    encode_fixed_32(header, crc);
    return std::string_view(block_);
}

std::string_view DataBlockBuilder::last_key() const {
    if (entry_count_ == 0) { return std::string_view(); }
    const char *entry = buffer_.data() + last_entry_offset;
    const uint16_t key_len = decode_fixed_16(entry);
    return std::string_view(entry, key_len);
}

void DataBlockBuilder::reset() {
    sealed_ = false;
    finished_ = false;
    compressor_id_ = 0;
    offset_ = 0;
    entry_count_ = 0;
    last_entry_offset = 0;
    compressed_buffer_.clear();
    block_.clear();
}

DataBlockReader::DataBlockReader(std::string_view block, const Compressor &compressor) : block_(block) {
    if (block_.size() < kDataBlockHeaderSize) { return; }

    const char *ptr = block.data();
    const uint32_t stored_crc = decode_fixed_32(ptr);
    const uint32_t computed_crc = mask(value(block_.data() + sizeof(uint32_t), block_.size() - sizeof(uint32_t)));
    if (stored_crc != computed_crc) { return; }

    compressor_id_ = decode_fixed_32(ptr);
    uncompressed_size_ = decode_fixed_32(ptr);
    entry_count_ = decode_fixed_32(ptr);
    if (uncompressed_size_ > kMaxDataBlockSize) { return; }
    if (entry_count_ > uncompressed_size_ / (sizeof(uint16_t) + sizeof(uint32_t))) { return; }

    const std::string_view payload = block_.substr(kDataBlockHeaderSize);
    if (compressor_id_ == 0) {
        if (payload.size() != uncompressed_size_) { return; }
        data_ = payload;
    } else {
        if (payload.empty() || uncompressed_size_ == 0) { return; }
        Compressor resolved;
        const Compressor *codec = &compressor;
        if (compressor.id != compressor_id_) {
            resolved = new_compressor_by_id(compressor_id_);
            codec = &resolved;
        }
        if (codec->id != compressor_id_ || codec->uncompress == nullptr || codec->get_uncompressed_length == nullptr) {
            return;
        }
        size_t reported_size = 0;
        if (!codec->get_uncompressed_length(payload.data(), payload.size(), &reported_size)) { return; }
        if (reported_size != uncompressed_size_) { return; }
        storage_.resize(uncompressed_size_);
        if (uncompressed_size_ != 0 && !codec->uncompress(payload.data(), payload.size(), storage_.data())) { return; }
        data_ = std::string_view(storage_.data(), storage_.size());
    }

    entries_.reserve(entry_count_);
    if (!parse_entries_() || entries_.size() != entry_count_) {
        entries_.clear();
        return;
    }
    valid_ = true;
}

size_t DataBlockReader::lower_bound(std::string_view target, const Comparator &cmp) const {
    if (!valid_) { return entries_.size(); }
    size_t lo = 0;
    size_t hi = entries_.size();
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        if (cmp.compare(entries_[mid].key, target) < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

bool DataBlockReader::find_offset(uint32_t in_block_offset, size_t *index) const {
    size_t lo = 0;
    size_t hi = entries_.size();
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        if (entries_[mid].in_block_offset < in_block_offset) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo == entries_.size() || entries_[lo].in_block_offset != in_block_offset) { return false; }
    if (index != nullptr) { *index = lo; }
    return true;
}

bool DataBlockReader::parse_entries_() {
    const char *p = data_.data();
    const char *limit = p + data_.size();
    while (p < limit) {
        const size_t record_offset = static_cast<size_t>(p - data_.data());
        if (static_cast<size_t>(limit - p) < sizeof(uint16_t)) { return false; }
        const uint16_t key_len = decode_fixed_16(p);
        if (static_cast<size_t>(limit - p) < static_cast<size_t>(key_len) + sizeof(uint32_t)) { return false; }
        const std::string_view key(p, key_len);
        p += key_len;
        const uint32_t value_len = decode_fixed_32(p);
        if (static_cast<size_t>(limit - p) < static_cast<size_t>(value_len)) { return false; }
        const std::string_view value(p, value_len);
        p += value_len;

        DataBlockEntry entry;
        entry.key = key;
        entry.value = value;
        entry.in_block_offset = static_cast<uint32_t>(record_offset);
        entries_.push_back(entry);
    }
    return true;
}

class DataBlockIterator : public Iterator {
  public:
    DataBlockIterator(const DataBlockReader &reader, Comparator comparator)
        : reader_(reader), comparator_(comparator), index_(reader.size()) {}

    bool valid() const override { return index_ < reader_.size(); }
    void seek_to_first() override { index_ = reader_.empty() ? reader_.size() : 0; }
    void seek_to_last() override { index_ = reader_.empty() ? reader_.size() : reader_.size() - 1; }
    void seek(std::string_view target) override { index_ = reader_.lower_bound(target, comparator_); }

    void next() override {
        assert(valid());
        ++index_;
    }

    void prev() override {
        assert(valid());
        index_ = (index_ == 0) ? reader_.size() : index_ - 1;
    }

    std::string_view key() const override {
        assert(valid());
        return reader_.entry(index_).key;
    }

    std::string_view value() const override {
        assert(valid());
        return reader_.entry(index_).value;
    }

    Status status() const override { return Status::ok(); }

  private:
    const DataBlockReader &reader_;
    Comparator comparator_;
    size_t index_;
};

Iterator *DataBlockReader::new_iterator(Comparator comparator) const {
    if (!valid_) { return new_error_iterator(Status::corruption("bad data block contents")); }
    if (empty()) { return new_empty_iterator(); }
    if (comparator.compare == nullptr) { comparator = new_byte_wise_comparator(); }
    return new DataBlockIterator(*this, comparator);
}

} // namespace ANCHORDB_NAMESPACE
