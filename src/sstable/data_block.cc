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

#include "sstable/data_block.h"
#include "anchordb/anchordb_namespace.h"
#include "anchordb/iterator.h"
#include "util/coding.h"
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

namespace {

bool decode_entry(const char *begin, const char *end, DataBlockEntry *entry) {
    const char *p = begin;

    uint32_t key_len = 0;
    p = get_varint_32_ptr(p, end, &key_len);
    if (p == nullptr || static_cast<size_t>(end - p) < static_cast<size_t>(key_len)) { return false; }

    entry->key = std::string_view(p, key_len);
    p += key_len;

    uint64_t value_len = 0;
    p = get_varint_64_ptr(p, end, &value_len);
    if (p == nullptr || value_len > static_cast<uint64_t>(end - p)) { return false; }

    entry->value = std::string_view(p, static_cast<size_t>(value_len));
    p += value_len;

    return p == end;
}

size_t encoded_entry_size(std::string_view key, std::string_view value) {
    return static_cast<size_t>(varint_len(key.size())) + key.size() + static_cast<size_t>(varint_len(value.size())) +
           value.size();
}

} // namespace

bool DataBlockBuilder::add_inline(std::string_view key, std::string_view value) {
    if (finished_ || sealed_) { return false; }
    if (key.size() > max_key_size_ || key.size() > std::numeric_limits<uint32_t>::max()) { return false; }
    if (offsets_.size() >= std::numeric_limits<uint32_t>::max()) { return false; }

    const size_t entry_size = encoded_entry_size(key, value);
    const size_t new_count = offsets_.size() + 1;
    const size_t new_entries_size = entries_.size() + entry_size;
    const size_t new_total_size = new_entries_size + (new_count * sizeof(uint32_t)) + kDataBlockInnerTrailerSize;

    if (new_total_size > block_size_) {
        if (!offsets_.empty()) { sealed_ = true; }
        return false;
    }

    const auto entry_offset = static_cast<uint32_t>(entries_.size());
    char varint[10];

    char *p = encode_varint_32(varint, static_cast<uint32_t>(key.size()));
    entries_.append(varint, static_cast<size_t>(p - varint));
    entries_.append(key.data(), key.size());

    p = encode_varint_64(varint, static_cast<uint64_t>(value.size()));
    entries_.append(varint, static_cast<size_t>(p - varint));
    entries_.append(value.data(), value.size());

    offsets_.push_back(entry_offset);
    return true;
}

bool DataBlockBuilder::add_blob(std::string_view key, const BlobHandle &handle) {
    char encoded[30];
    char *p = encode_varint_64(encoded, handle.file_id);
    p = encode_varint_64(p, handle.offset);
    p = encode_varint_64(p, handle.size);
    return add_inline(key, std::string_view(encoded, static_cast<size_t>(p - encoded)));
}

std::string_view DataBlockBuilder::last_key() const noexcept {
    if (offsets_.empty()) { return std::string_view(); }

    const char *begin = entries_.data() + offsets_.back();
    const char *end = entries_.data() + entries_.size();
    uint32_t key_len = 0;
    const char *key = get_varint_32_ptr(begin, end, &key_len);
    if (key == nullptr) { return std::string_view(); }
    return std::string_view(key, key_len);
}

std::string_view DataBlockBuilder::finish() {
    if (finished_) { return block_; }

    block_.clear();
    block_.reserve(entries_.size() + offsets_.size() * sizeof(uint32_t) + kDataBlockInnerTrailerSize);
    block_.append(entries_);
    for (uint32_t offset : offsets_) { put_fixed_32(&block_, offset); }
    put_fixed_32(&block_, static_cast<uint32_t>(offsets_.size()));

    finished_ = true;
    sealed_ = true;
    return block_;
}

void DataBlockBuilder::reset() noexcept {
    entries_.clear();
    block_.clear();
    offsets_.clear();
    sealed_ = false;
    finished_ = false;
}

DataBlockReader::DataBlockReader(std::string_view body) : body_(body) {
    if (body_.size() < kDataBlockInnerTrailerSize) { return; }

    const char *data = body_.data();
    slot_count_ = decode_fixed_32(data + body_.size() - kDataBlockInnerTrailerSize);
    const size_t offsets_size = static_cast<size_t>(slot_count_) * sizeof(uint32_t);
    if (offsets_size > body_.size() - kDataBlockInnerTrailerSize) { return; }

    offsets_offset_ = body_.size() - kDataBlockInnerTrailerSize - offsets_size;
    entries_size_ = offsets_offset_;

    if (slot_count_ == 0) {
        if (entries_size_ != 0) { return; }
        valid_ = true;
        return;
    }

    uint32_t previous_offset = 0;
    for (size_t i = 0; i < slot_count_; ++i) {
        const uint32_t offset = offset_at(i);
        if (offset >= entries_size_) { return; }
        if (i == 0) {
            if (offset != 0) { return; }
        } else if (offset <= previous_offset) {
            return;
        }
        previous_offset = offset;
    }

    const char *entries_end = data + entries_size_;
    for (size_t i = 0; i < slot_count_; ++i) {
        const char *begin = data + offset_at(i);
        const char *end = i + 1 < slot_count_ ? data + offset_at(i + 1) : entries_end;
        DataBlockEntry entry;
        if (!decode_entry(begin, end, &entry)) { return; }
    }

    valid_ = true;
}

uint32_t DataBlockReader::offset_at(size_t index) const noexcept {
    return decode_fixed_32(body_.data() + offsets_offset_ + (index * sizeof(uint32_t)));
}

size_t DataBlockReader::lower_bound(std::string_view target, const Comparator &cmp) const {
    if (!valid_) { return 0; }

    Comparator comparator = cmp;
    if (comparator.compare == nullptr) { comparator = new_byte_wise_comparator(); }
    size_t low = 0;
    size_t high = slot_count_;
    while (low < high) {
        const size_t mid = low + (high - low) / 2;
        if (comparator.compare(key(mid), target) < 0) {
            low = mid + 1;
        } else {
            high = mid;
        }
    }
    return low;
}

DataBlockEntry DataBlockReader::entry(size_t index) const {
    assert(valid_);
    assert(index < slot_count_);

    const char *begin = body_.data() + offset_at(index);
    const char *end = index + 1 < slot_count_ ? body_.data() + offset_at(index + 1) : body_.data() + entries_size_;
    DataBlockEntry result;
    const bool decoded = decode_entry(begin, end, &result);
    assert(decoded);
    (void)decoded;
    return result;
}

std::string_view DataBlockReader::key(size_t index) const {
    assert(valid_);
    assert(index < slot_count_);

    const char *begin = body_.data() + offset_at(index);
    const char *end = body_.data() + entries_size_;
    uint32_t key_len = 0;
    const char *key_data = get_varint_32_ptr(begin, end, &key_len);
    if (key_data == nullptr) { return std::string_view(); }
    return std::string_view(key_data, key_len);
}

bool DataBlockReader::decode_blob(std::string_view value, BlobHandle *handle) {
    if (handle == nullptr) { return false; }

    const char *p = value.data();
    const char *end = p + value.size();

    BlobHandle decoded;
    p = get_varint_64_ptr(p, end, &decoded.file_id);
    if (p == nullptr) { return false; }
    p = get_varint_64_ptr(p, end, &decoded.offset);
    if (p == nullptr) { return false; }
    p = get_varint_64_ptr(p, end, &decoded.size);
    if (p == nullptr || p != end) { return false; }

    *handle = decoded;
    return true;
}

bool DataBlockReader::blob_entry(size_t index, BlobHandle *handle) const {
    if (!valid_ || index >= slot_count_) { return false; }
    return decode_blob(entry(index).value, handle);
}

namespace {

class DataBlockIter final : public Iterator {
  public:
    DataBlockIter(const DataBlockReader &reader, Comparator comparator)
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
        index_ = index_ == 0 ? reader_.size() : index_ - 1;
    }

    std::string_view key() const override {
        assert(valid());
        return reader_.key(index_);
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

} // namespace

Iterator *DataBlockReader::new_iterator(Comparator comparator) const {
    if (!valid_) { return new_error_iterator(Status::corruption("bad data block contents")); }
    if (empty()) { return new_empty_iterator(); }
    if (comparator.compare == nullptr) { comparator = new_byte_wise_comparator(); }
    return new DataBlockIter(*this, comparator);
}

} // namespace ANCHORDB_NAMESPACE
