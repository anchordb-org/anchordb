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
#include "anchordb/status.h"
#include "db/db_format.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

class WritableFileWriter;
class SequentialFileReader;

// Self-describing record format shared by -Data.adb and the WiscKey value log.
// The encode/decode functions below are the single implementation of the
// layout, used by every reader and writer of these files.  See
// SSTABLE_FORMAT.md for the wire format.

inline constexpr size_t kDataRecordCrcSize = sizeof(uint32_t);       // 4
inline constexpr size_t kDataRecordTimestampSize = sizeof(uint64_t); // 8

// Fixed prefix before key_size: crc + timestamp + type.
inline constexpr size_t kDataRecordHeaderSize = kDataRecordCrcSize + kDataRecordTimestampSize + sizeof(uint8_t); // 13

// Fixed on-disk size of the key_size field.
inline constexpr size_t kDataRecordKeySizeSize = sizeof(uint16_t); // 2

// Largest key a record may carry; the writer rejects a larger key and decoders
// report it as corruption.
inline constexpr size_t kDataRecordMaxKeySize = UINT16_MAX;

// Largest size of one record file.  Index slots address records with 32-bit
// offsets, so writers reject an append that would exceed this limit.
inline constexpr uint64_t kMaxRecordFileSize = uint64_t{1} << 32; // 4 GiB

// True when appending `len` more bytes to a file of `current_size` stays within
// kMaxRecordFileSize.
inline bool record_file_fits(uint64_t current_size, size_t len) {
    return current_size <= kMaxRecordFileSize && static_cast<uint64_t>(len) <= kMaxRecordFileSize - current_size;
}

// --- vLog file header -------------------------------------------------------
//
// Fixed header at the start of every vLog file, recording the codec used by
// Compressed records in that file.  Readers load it once when opening the file.
inline constexpr uint32_t kVLogFileMagic = 0x4C564E41; // "ANVL" in little-endian
inline constexpr uint32_t kVLogFileFormatVersion = 1;
inline constexpr size_t kVLogFileHeaderSize = 4 * sizeof(uint32_t); // 16 bytes

// Appends a vLog file header for `codec_id` (0 = blobs stored verbatim).
void append_vlog_file_header(std::string *dst, uint32_t codec_id);

// Parses one vLog file header from `header`, validating magic, version and
// checksum.  Returns corruption on any mismatch.
Status parse_vlog_file_header(std::string_view header, uint32_t *codec_id, uint32_t *version);

// A fully decoded record.  `key` and `value` are zero-copy views into the
// decoded buffer and must not outlive it.
struct ParsedDataRecord {
    std::string_view key;
    std::string_view value;
    EntryType type = EntryType::Inline;
    uint64_t timestamp = 0;

    // True when this record holds an uncompressed large value from the vLog.
    bool is_blob() const { return type == EntryType::Blob; }
    // True when this is a vLog record whose `value` bytes are compressed with
    // the codec named by the enclosing vLog file header.
    bool is_compressed() const { return type == EntryType::Compressed; }
    // True for either vLog record kind; both are addressed by a BlobHandle.
    bool is_vlog_blob() const { return is_vlog_blob_type(type); }
    // True when this record marks a deleted key.
    bool is_deletion() const { return type == EntryType::Tombstone; }
};

// Exact number of bytes encode_data_record() appends for the given sizes.
size_t data_record_encoded_len(size_t key_size, size_t value_size);

// Appends one record to *dst and returns the number of bytes appended.
// `key` must not exceed kDataRecordMaxKeySize and `type` must be a valid
// EntryType; both are asserted.
size_t encode_data_record(std::string *dst, uint64_t timestamp, std::string_view key, std::string_view value_bytes,
                          EntryType type);

// Decodes one record from the front of *input and advances *input past it, so a
// buffer holding several records can be walked.  Views in *result point into the
// original buffer.
Status decode_data_record(std::string_view *input, ParsedDataRecord *result);

// Decodes exactly one complete record from `record` (no trailing bytes).
Status decode_data_record(std::string_view input, ParsedDataRecord *result);

// Where a record landed inside a record file: absolute header offset and total
// encoded size.  This is what an index slot records.
struct DataRecordLocation {
    uint64_t offset = 0;
    uint32_t size = 0;
};

// Append-only writer for the shared record format, used by both -Data.adb and
// the vLog.  It encodes records and tracks the append offset but does not own
// `dest`: the caller opens the file and keeps it alive through flush(), sync()
// or close().  Destruction neither flushes nor closes.
//
// With a non-null `compressor`, add() accepts EntryType::Compressed and falls
// back to an uncompressed Blob record when the value is below
// compression_min_size, the codec is disabled, or compression does not shrink
// it.  The caller must have written a matching vLog file header.  -Data.adb
// never uses Compressed.
//
// File-operation errors are sticky: later calls return the same Status without
// writing, except close(), which still releases the file first.
//
// Not thread-safe.
class DataRecordWriter {
  public:
    // `initial_size` is the number of bytes already present in `dest` (0 for a
    // fresh file).  `seal_size` 0 disables sealing.  The compression arguments
    // drive Compressed records; pass a default Compressor for -Data.adb.
    DataRecordWriter(WritableFileWriter *dest, uint64_t initial_size, uint64_t seal_size = 0,
                     Compressor compressor = Compressor{}, int compression_level = 1, size_t compression_min_size = 0);

    DataRecordWriter(const DataRecordWriter &) = delete;
    DataRecordWriter &operator=(const DataRecordWriter &) = delete;

    // Encodes one record and appends it; the key limit and entry type are
    // checked before anything is written.  On success fills *out (if non-null)
    // with the record's location.
    Status add(std::string_view key, std::string_view value_bytes, EntryType type, uint64_t timestamp,
               DataRecordLocation *out);

    // Appends an already-encoded record without revalidating its bytes.
    // Returns Status::invalid_argument if the record cannot fit in a 32-bit
    // location.
    Status append(std::string_view encoded_record, DataRecordLocation *out);

    // Bytes appended so far (also the offset of the next record).
    uint64_t size() const { return size_; }

    // True once size() has reached the seal threshold; always false when
    // sealing is disabled.
    bool sealed() const { return seal_size_ != 0 && size_ >= seal_size_; }

    // Sticky status of the writer: non-ok once a file operation has failed.
    const Status &status() const { return status_; }

    Status flush();
    Status sync();
    Status close();

  private:
    WritableFileWriter *dest_;
    uint64_t size_;
    uint64_t seal_size_;
    Compressor compressor_;
    int compression_level_;
    size_t compression_min_size_;
    Status status_;
};

// Sequential reader for the record format, used by both -Data.adb and the vLog.
// It borrows `reader` and bounds reads by the file size, so there is no
// end-of-file flag: read while !done().  Returned key/value views point into the
// internal buffer and are valid only until the next next() call.
//
// A non-ok result means corruption or I/O error; the position is then
// unspecified, so the reader should not be reused.  Not thread-safe.
class DataRecordReader {
  public:
    // `reader` is borrowed and must outlive this object; `file_size` is the
    // file's byte length.
    DataRecordReader(SequentialFileReader *reader, size_t file_size);

    DataRecordReader(const DataRecordReader &) = delete;
    DataRecordReader &operator=(const DataRecordReader &) = delete;

    ~DataRecordReader();

    // Reads, validates and decodes the next record.  Must not be called once
    // done() is true.
    Status next(ParsedDataRecord *result);

    // True once position() has reached the file size.
    bool done() const { return pos_ >= size_; }

    // Absolute file offset of the next record.
    size_t position() const { return pos_; }
    size_t size() const { return size_; }

  private:
    // Reads exactly `n` bytes and appends them to buffer_.
    Status read_exact_(size_t n);

    // Reads one varint32 a byte at a time so it never reads past the varint.
    Status read_varint_32_(uint32_t *value);

    SequentialFileReader *reader_;
    size_t size_ = 0;
    size_t pos_ = 0;
    // Bytes of the record currently being decoded; returned views point here.
    std::string buffer_;
};

// Sequential decoder for records already in memory, typically the bytes fetched
// at an index handle's offset.  The buffer is borrowed and must outlive the
// reader; returned views point into it.  A truncated record is reported as
// corruption and leaves the position unchanged.  Not thread-safe.
class DataRecordBufferReader {
  public:
    explicit DataRecordBufferReader(std::string_view buffer) : buffer_(buffer) {}

    DataRecordBufferReader(const DataRecordBufferReader &) = delete;
    DataRecordBufferReader &operator=(const DataRecordBufferReader &) = delete;

    // Decodes the next record: fills *result and clears *done when a record was
    // decoded, sets *done when the buffer is exhausted.
    Status next(ParsedDataRecord *result, bool *done);

    // True when no bytes remain.
    bool done() const { return pos_ >= buffer_.size(); }

    // Bytes not yet consumed.
    size_t remaining() const { return buffer_.size() - pos_; }

    // Restarts decoding from the beginning of the buffer.
    void reset() { pos_ = 0; }

  private:
    std::string_view buffer_;
    size_t pos_ = 0;
};

} // namespace ANCHORDB_NAMESPACE
