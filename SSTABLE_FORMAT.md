# SSTable On-Disk Format

This document describes the current index file format and retains the legacy
data-block and vLog layouts until those sections are rewritten.

## Conventions

- All fixed-width integers are **little-endian** (`encode_fixed_16/32/64` in
  `src/util/coding.h`).
- `varint` means unsigned LEB128 (little-endian base-128, 7 data bits per byte,
  MSB is the continuation flag).
- Sizes are byte counts. Offsets are absolute within the named file unless
  explicitly described as block-local.
- Keys stored in the index blocks and summary entries are **user keys**;
  timestamps are stored separately with each index entry.
- `EntryType` is a single byte:

  | Value  | Name         | Meaning                                                          |
  | ------ | ------------ | ---------------------------------------------------------------- |
  | `0x00` | `Tombstone`  | Key deletion marker                                              |
  | `0x01` | `Inline`     | Value stored inline in `-Data.adb`                               |
  | `0x02` | `Blob`       | Verbatim value stored in a vLog file                             |
  | `0x03` | `Compressed` | vLog-only record whose value bytes are a compressed blob payload |

### File overview

| File / region | Status  | Contents                                                         |
| ------------- | ------- | ---------------------------------------------------------------- |
| `-Index.adb`  | current | Single index file: index blocks, summary, filter, footer         |
| `-Data.adb`   | legacy  | Framed, optionally compressed blocks of inline/tombstone records |
| vLog files    | legacy  | Concatenated data records whose `EntryType` is `Blob`            |

The legacy data and vLog layouts are preserved in the final section of this
document until they are rewritten.

---

## 1. Index File

The index is a single file containing four regions in order:

1. **Index blocks** starting at offset 0, back-to-back.
2. **Summary** at `summary_offset` with length `summary_size`.
3. **Filter** at `filter_offset` with length `filter_size`.
4. **Footer** as the final 52 bytes of the file.

```
offset 0
+------------------------------------------------------------+
| Index blocks (variable number, variable stored sizes)      |
|   each block is self-contained with its own 12-byte header |
+------------------------------------------------------------+
| Summary (summary_size bytes)                               |
+------------------------------------------------------------+
| Filter (filter_size bytes, empty when disabled)            |
+------------------------------------------------------------+
| Footer (52 bytes)                                          |
+------------------------------------------------------------+
```

Index blocks are local to the file and their offsets are small enough to be
stored as `uint32_t` in index slots and summary entries. The footer uses 64-bit
offsets for the summary and filter regions:

| Offset | Width | Field            | Description                                                    |
| ------ | ----- | ---------------- | -------------------------------------------------------------- |
| 0      | 4B    | `magic`          | ASCII `ANDI`                                                   |
| 4      | 4B    | `version`        | Currently `1`                                                  |
| 8      | 8B    | `summary_offset` | Absolute byte offset of the summary body                       |
| 16     | 4B    | `summary_size`   | Summary body byte length (no trailer)                          |
| 20     | 8B    | `filter_offset`  | Absolute byte offset of the filter body                        |
| 28     | 4B    | `filter_size`    | Filter body byte length (no trailer; `0` when disabled)        |
| 32     | 4B    | `compressor_id`  | `Compressor::id` for index blocks; `0` = stored verbatim       |
| 36     | 4B    | `block_size`     | Uncompressed index-block segment size                          |
| 40     | 4B    | `block_count`    | Number of index blocks, equal to the number of summary entries |
| 44     | 4B    | `filter_id`      | Filter id used to build the filter; `0` = no filter            |
| 48     | 4B    | `key_count`      | Number of distinct user keys fed to the filter                 |

The footer contains no checksum of its own. Readers validate its magic and
version, then use its offsets/sizes and metadata to load the summary and filter
bodies and to read index blocks from the summary entries.

### Index writer / reader flow

- `IndexWriter` writes sealed index blocks directly to the file as entries are
  added. On `finish()` it flushes the trailing partial block, writes the summary
  body, writes the filter body, and appends the footer.
- `IndexReader` reads the footer first, loads the summary and filter bodies into
  memory using the footer offsets/sizes, and constructs `SummaryReader` and
  `FilterReader`. Index blocks are read lazily, one block at a time, using the
  offset and stored size from the summary entry.

---

## 2. Index Block

An index block is a fixed-size, self-contained segment. Index blocks are written
back-to-back from offset 0 with no file-level index header or trailer. Each
block keeps its own 12-byte header. Layout and code are in
`src/sstable/index_block.{h,cc}`.

```
 +------------------------------------------------------------+
 | Header (12B)                                               |
 |   crc                 4B  crc32 over the block             |
 |   slot_count          4B  total slots in this block        |
 |   free_space_boundary 4B  first byte of the payload        |
 |                           region (grows down from the end) |
 +------------------------------------------------------------+
 | Forward slot array (grows up from offset 12)               |
 |   slot[0]   : 15 bytes (detailed layout below)             |
 |   slot[1]   : 15 bytes                                     |
 |   ...                                                      |
 |   slot[N-1] : 15 bytes                                     |
 +------------------------------------------------------------+
 |                       free space                           |
 +------------------------------------------------------------+
 | Backward payload region (grows down from end of segment)   |
 |   entry[N-1] : [ key_len 2B | key | timestamp 8B ]         |
 |   ...                                                      |
 |   entry[0]   : [ key_len 2B | key | timestamp 8B ]         |
 +------------------------------------------------------------+
```

### Header (12 bytes)

| Offset | Width | Field                 | Description                                      |
| ------ | ----- | --------------------- | ------------------------------------------------ |
| 0      | 4     | `crc`                 | Masked CRC32 over bytes 4 through block end      |
| 4      | 4     | `slot_count`          | Number of slots/entries in the block             |
| 8      | 4     | `free_space_boundary` | Block-local start of the backward payload region |

An empty block stores `free_space_boundary = block_size`.

### Forward slot (15 bytes)

Slots are stored in ascending key order, immediately after the header. Slot `i`
starts at block-local offset `12 + i * 15`.

```
 slot (15 bytes), offsets relative to the start of the slot
 +-----------------------+-----------+---------------------------+-----------------------------+--------------------+
 | key_local_offset (2B) | type (1B) | file_id/block_offset (4B) | block_size/record_size (4B) | record_offset (4B) |
 +-----------------------+-----------+---------------------------+-----------------------------+--------------------+
```

| Offset | Width | Field                        | Description                                                       |
| ------ | ----- | ---------------------------- | ----------------------------------------------------------------- |
| 0      | 2     | `key_local_offset`           | Block-local offset of the payload entry (`key_len` field)         |
| 2      | 1     | `type`                       | `EntryType`                                                       |
| 3      | 4     | `file_id` / `block_offset`   | Blob: vLog file id. Inline: absolute data-block offset            |
| 7      | 4     | `block_size` / `record_size` | Inline: stored data-block size. Blob: full record size            |
| 11     | 4     | `record_offset`              | Inline: in-block record offset. Blob: absolute vLog record offset |

The fields above form `InlineValueHandle { type, block_offset, block_size, record_offset }` / `VlogValueHandle { type, file_id, record_size, record_offset }`.
The 4-byte field and `record_offset` are interpreted by `type`:

- **Inline:** `block_offset` is the absolute offset of the
  framed data block in `-Data.adb`, `record_offset` is the record's byte offset
  inside the uncompressed block, and `block_size` is the stored block size.
- **Blob:** `file_id` is the vLog file id, and `record_offset`, `record_size` cover the
  whole encoded record in that vLog file, starting at its header.

Because a blob's absolute vLog offset is 32 bits, a vLog file is hard-capped at
4 GiB; the same ceiling applies to `-Data.adb` through its 32-bit block offset.

### Backward payload entry

The payload grows downward from the end of the segment; each entry is:

```
 +--------------+-----------+----------------+
 | key_len (2B) | key_bytes | timestamp (8B) |
 +--------------+-----------+----------------+
```

`slot.key_local_offset` points at the `key_len` field.
`last_key()` returns the last added key, and the timestamp is stored with the
payload so the index block is self-describing.

### Sizing and constraints

| Constant                 | Value                          | Meaning                |
| ------------------------ | ------------------------------ | ---------------------- |
| `kIndexBlockHeaderSize`  | 12 B                           | Header size            |
| `kIndexSlotSize`         | 15 B                           | Fixed slot size        |
| `kDefaultIndexBlockSize` | 4096 B                         | Default segment size   |
| `kIndexBlockAlignment`   | 4096 B                         | Segment size alignment |
| `kMinIndexBlockSize`     | 4096 B                         | Minimum segment size   |
| `kMaxIndexBlockSize`     | 65536 B                        | Maximum segment size   |
| effective max key size   | `min(requested, block_size/4)` | Enforced by the writer |

- `block_size` is clamped to `[4 KiB, 64 KiB]` and rounded up to a 4 KiB
  multiple. The uncompressed segment is always exactly this size.
- `key_local_offset` is 16-bit, so every payload offset (and therefore the whole
  addressable segment) must fit in `uint16_t`.
- An entry consumes `15 + 2 + key_size + 8` bytes (slot plus payload). The block
  is sealed when the next entry would not fit or would push
  `free_space_boundary` beyond `UINT16_MAX`.
- On disk, a block may be compressed. The summary entry records the stored
  (possibly compressed) size, and the footer's `compressor_id` records the
  codec. Compression is applied **per block**; there is no other framing around
  the index blocks.

### Index iterator value (in-memory only)

`IndexBlockReader::new_iterator()` exposes each entry's value as a packed
21-byte record (not stored in this form on disk):

```
 +-----------+---------------------------+-----------------------------+-------------------+----------------+
 | type (1B) | file_id/block_offset (4B) | record_size/block_size (4B) | record_offset (4B) | timestamp(8B) |
 +-----------+---------------------------+-----------------------------+-------------------+----------------+
```

---

## 3. Summary

The summary is a body-only section inside `-Index.adb` (**no trailer, magic,
version, CRC, compressor id, block size, or entry count in the section itself**).
Metadata lives in the footer. One entry is written per index block, in ascending
key order, mapping the block's greatest key to its location in the index blocks
region. Layout and code are in `src/sstable/summary.{h,cc}`.

### Entry

| Width     | Field          | Description                                               |
| --------- | -------------- | --------------------------------------------------------- |
| 2B        | `key_len`      | `uint16_t` length of the separator key                    |
| `key_len` | `key_bytes`    | Greatest key in the referenced index block                |
| 4B        | `block_offset` | Absolute byte offset of the block in the index file       |
| 4B        | `stored_size`  | On-disk byte length of the stored block at `block_offset` |

Readers seek by taking the first entry whose key is `>= target`. A missing entry
means the target is past the last block. Entries are not individually
checksummed. A malformed or truncated entry invalidates the summary.

---

## 4. Filter

The filter is a body-only section inside `-Index.adb` (**no header or trailer**).
It stores one membership filter for the whole table, built from the distinct user
keys in ascending order (consecutive duplicates dropped). Layout and code are in
`src/sstable/filter.{h,cc}`.

```
 +----------------------------------------------------------+
 | filter bytes produced by Filter::create()                |
 +----------------------------------------------------------+
```

Metadata comes from the footer:

| Field         | Description                                                 |
| ------------- | ----------------------------------------------------------- |
| `filter_id`   | Filter implementation id; `0` means no filter is configured |
| `key_count`   | Number of distinct keys fed to the filter                   |
| `filter_size` | Byte length of the filter body                              |

Notes:

- `FilterReader` receives `filter_data`, `filter_id`, and `key_count` from the
  footer. It is valid only when the configured filter id matches `filter_id` and
  the filter provides `key_may_match`.
- An invalid or mismatched filter is treated conservatively (`key_may_match`
  returns true).
- `key_count == 0` proves absence for every key; a non-empty count with no
  filter bytes also falls back to conservative `true`.
- When no filter is configured, the footer stores `filter_id = 0`,
  `key_count = 0`, and `filter_size = 0`, and no filter bytes are written.

---

# Legacy Data and vLog Layouts (Pending Rewrite)

> The layouts below are retained from the previous separate-file design until
> the data-block and vLog sections are rewritten.

`-Data.adb` and the vLog use the **same record format**. An inline index slot
addresses a framed data block by `(block_offset, stored_size)` plus the record's
`in_block_offset`; the record header starts at that in-block offset. A blob's
index slot addresses the complete vLog record by
`(file_id, record_offset, record_size)`.

### vLog/Data file header

Every vLog/Data file starts with a fixed 16-byte header before its first record. It
records/blocks the codec used by `Compressed` records/blocks in that file, so changing the
codec option never makes an existing vLog/data-block unreadable. Records/blocks stored
verbatim may coexist with compressed records/blocks in the same file.

```
offset 0
+------------+----------------+--------------+-------------------------------+
| crc32 (4B) | magic (4B)     | version (4B) | codec (4B)                    |
|            | "ANVL"/ "ANDB" | 1            | Compressor::id (0 = verbatim) |
+------------+----------------+--------------+-------------------------------+
             |<--------------------- CRC-covered-region --------------------->|
```

- The masked CRC32 covers the magic, version, and codec fields.
- `codec` is a `Compressor::id` (for example `0x2001` for Zstd); `0` means no
  codec is configured for the file, and a `Compressed` record/blocks is then invalid.
- Readers load this header once when they open the file and cache the resolved
  codec alongside the descriptor; record resolution never re-reads it.
- The first record starts at `kVLogFileHeaderSize` (16). `VersionSet` vLog
  head/tail offsets are physical file offsets and therefore account for it.

---

## Legacy vLog Record

Used by `-Data.adb` and the WiscKey value log. Encode/decode lives in
`src/sstable/data_record.{h,cc}` and is shared by `RecordWriter`,
`RecordReader`, and `RecordBufferReader`.

```
 offset 0
 +------------+----------------+-----------+--------------------+---------------+-----------+---------------------+-------------+
 | crc32 (4B) | timestamp (8B) | type (1B) | is_compressed (1B) | key_size (2B) | key_bytes | value_size (varint) | value_bytes |
 +------------+----------------+-----------+--------------------+---------------+-----------+---------------------+-------------+
              |<--------------------------------------------- CRC-covered region ---------------------------------------------->|
```

| Field           | Width        | Description                                                      |
| --------------- | ------------ | ---------------------------------------------------------------- |
| `crc32`         | 4B           | Masked CRC32 over every byte after this field                    |
| `timestamp`     | 8B           | `uint64_t`, record timestamp                                     |
| `type`          | 1B           | `EntryType` (`0x0` tombstone, `0x1` inline, `0x2` blob)          |
| `is_compressed` | 1B           | `bool` flag (`true` compressed, `false` not-compressed)          |
| `key_size`      | 2B           | `uint16_t`, byte length of `key_bytes`                           |
| `key_bytes`     | `key_size`   | User key                                                         |
| `value_size`    | 1–5B         | `varint32`, byte length of `value_bytes`                         |
| `value_bytes`   | `value_size` | Raw value, or the compressed payload if `is_compressed` = `true` |

Notes:

- The CRC is computed over `timestamp` through the end of `value_bytes`
  (everything after the CRC field) and then written into the leading field.
- `key_size` is limited to `kDataRecordMaxKeySize = 65535`.
- `value_size` is limited to `UINT32_MAX`.
- Encoded length:
  `14 + 2 + key_size + varint_len(value_size) + value_size`.
- For `is_compressed` = `true`, `value_size` and `value_bytes` describe the stored compressed
  payload; the CRC covers those stored bytes, and the uncompressed length comes
  from the codec in the vLog file header.
- Records are concatenated with no padding; a reader walks them by decoding one
  record and advancing by its encoded length.

---

## Legacy Data Blocks

`-Data.adb` is a run of whole-record blocks. `DataBlockBuilder` groups records
until the target size is reached (a block is never split inside a record and may
exceed the target by one record). `TableBuilder` compresses each block with the
table's data codec and appends it with a 8-byte header:

```
 +------------+-------------------+------------------------+--------------------+
 | crc32 (4B) | is_compressed(1B) | uncompressed_size (4B) | stored block bytes |
 +------------+-------------------+------------------------+--------------------+
              |<---------------------- CRC-covered-region --------------------->|
```

- `stored block bytes` are the codec output when the summary's
  `data_compressor_id` is nonzero, otherwise the plain block.
- Blocks are not padded; `stored_size` is carried by every index slot that points
  into the block, including the 4-byte header.
- The uncompressed block is a concatenation of data records, with no
  per-block record index: the index slot carries the record's in-block offset.
- `data_block_size` in the summary is the writer's target; it is not a hard
  decoded-size limit. Readers reject a decoded block larger than 64 MiB
  (`kMaxDataBlockSize`) to bound allocation.

---
