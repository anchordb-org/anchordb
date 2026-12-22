# SSTable On-Disk Format

This document describes the current index file format, data-block layout, and
vLog entry format.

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
  | `0x01` | `Inline`     | Value stored inline in `-data.andb`                              |
  | `0x02` | `Blob`       | Verbatim value stored in a vLog file                             |
  | `0x03` | `Compressed` | vLog-only record whose value bytes are a compressed blob payload |

### File overview

| File / region | Contents                                                   |
| ------------- | ---------------------------------------------------------- |
| `-index.andb` | Single index file: index blocks, summary, filter, footer   |
| `-data.andb`  | Framed, optionally compressed blocks, data summary, footer |
| vLog files    | Concatenated vLog entries; no file header or footer        |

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

Index slots and summary entries store their file offsets as 64-bit integers and
their sizes as 32-bit integers. The footer uses 64-bit offsets for the summary
and filter regions:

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
  memory using the footer offsets/sizes, and constructs `IndexSummaryReader` and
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
 |   slot[0]   : 19 bytes (detailed layout below)             |
 |   slot[1]   : 19 bytes                                     |
 |   ...                                                      |
 |   slot[N-1] : 19 bytes                                     |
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

### Forward slot (19 bytes)

Slots are stored in ascending key order, immediately after the header. Slot `i`
starts at block-local offset `12 + i * 19`.

```
 slot (19 bytes), offsets relative to the start of the slot
 +-----------------------+-----------+---------------------------+-------------------------------+---------------------------------+
 | key_local_offset (2B) | type (1B) | block_size/file_id (4B)   | entry_offset/record_size (4B) | block_offset/record_offset (8B) |
 +-----------------------+-----------+---------------------------+-------------------------------+---------------------------------+
```

| Offset | Width | Field                            | Description                                                                     |
| ------ | ----- | -------------------------------- | ------------------------------------------------------------------------------- |
| 0      | 2     | `key_local_offset`               | Block-local offset of the payload entry (`key_len` field)                       |
| 2      | 1     | `type`                           | `EntryType`                                                                     |
| 3      | 4     | `block_size` / `file_id`         | Inline/tombstone: stored data-block size. Blob: vLog file id                    |
| 7      | 4     | `entry_offset` / `record_size`   | Inline/tombstone: in-block record offset. Blob: full record size                |
| 11     | 8     | `block_offset` / `record_offset` | Inline/tombstone: absolute data-block offset. Blob: absolute vLog record offset |

The fields above form `IndexValueHandle`. Inline/tombstone entries use
`{ type, block_size, entry_offset, block_offset }`; blobs use
`{ type, file_id, record_size, record_offset }`. The first two lanes are
32-bit and are shared between the inline and blob interpretations; the third
lane is a 64-bit absolute file offset. The fields are interpreted by `type`:

- **Inline:** `block_offset` is the absolute offset of the
  framed data block in `-data.andb`, `entry_offset` is the record's byte offset
  inside the uncompressed block, and `block_size` is the stored block size.
- **Blob:** `file_id` is the vLog file id, and `record_offset`, `record_size` cover the
  whole encoded record in that vLog file, starting at its header.

The 64-bit offset fields remove the former 4 GiB ceiling on vLog files and
`-data.andb`.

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
| `kIndexSlotSize`         | 19 B                           | Fixed slot size        |
| `kDefaultIndexBlockSize` | 4096 B                         | Default segment size   |
| `kIndexBlockAlignment`   | 4096 B                         | Segment size alignment |
| `kMinIndexBlockSize`     | 4096 B                         | Minimum segment size   |
| `kMaxIndexBlockSize`     | 65536 B                        | Maximum segment size   |
| effective max key size   | `min(requested, block_size/4)` | Enforced by the writer |

- `block_size` is clamped to `[4 KiB, 64 KiB]` and rounded up to a 4 KiB
  multiple. The uncompressed segment is always exactly this size.
- `key_local_offset` is 16-bit, so every payload offset (and therefore the whole
  addressable segment) must fit in `uint16_t`.
- An entry consumes `19 + 2 + key_size + 8` bytes (slot plus payload). The block
  is sealed when the next entry would not fit or would push
  `free_space_boundary` beyond `UINT16_MAX`.
- On disk, a block may be compressed. The summary entry records the stored
  (possibly compressed) size, and the footer's `compressor_id` records the
  codec. Compression is applied **per block**; there is no other framing around
  the index blocks.

### Index iterator value (in-memory only)

`IndexBlockReader::new_iterator()` exposes each entry's value as a packed
25-byte record (not stored in this form on disk):

```
 +-----------+---------------------------+-------------------------------+----------------------+----------+---------------+
 | type (1B) | block_size/file_id (4B)   | entry_offset/record_size (4B) | block_offset/record_offset (8B) | timestamp(8B) |
 +-----------+---------------------------+-------------------------------+----------------------+----------+---------------+
```

---

## 3. Summary

The summary is a body-only section inside `-index.andb` (**no trailer, magic,
version, CRC, compressor id, block size, or entry count in the section itself**).
Metadata lives in the footer. One entry is written per index block, in ascending
key order, mapping the block's greatest key to its location in the index blocks
region. Layout and code are in `src/sstable/index_summary.{h,cc}`.

### Entry

| Width     | Field          | Description                                                          |
| --------- | -------------- | -------------------------------------------------------------------- |
| 2B        | `key_len`      | `uint16_t` length of the separator key                               |
| `key_len` | `key_bytes`    | Greatest key in the referenced index block                           |
| 8B        | `block_offset` | `uint64_t` absolute byte offset of the block in the index file       |
| 4B        | `stored_size`  | `uint32_t` on-disk byte length of the stored block at `block_offset` |

Readers seek by taking the first entry whose key is `>= target`. A missing entry
means the target is past the last block. Entries are not individually
checksummed. A malformed or truncated entry invalidates the summary.

---

## 4. Filter

The filter is a body-only section inside `-index.andb` (**no header or trailer**).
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

## 5. Data Blocks

`-data.andb` is a run of framed data blocks produced by `DataBlockBuilder` and
parsed by `DataBlockReader`; layout and code are in
`src/sstable/data_block.{h,cc}`. Each block is self-contained: the builder
compresses the whole record payload and writes the header before returning the
finished block through `finish()`.

### Block header (16 bytes)

| Offset | Width | Field               | Description                                               |
| ------ | ----- | ------------------- | --------------------------------------------------------- |
| 0      | 4B    | `crc32`             | Masked CRC32 over bytes 4 through the end of the block    |
| 4      | 4B    | `compressor_id`     | `Compressor::id`; `0` = verbatim payload                  |
| 8      | 4B    | `uncompressed_size` | `uint32_t` byte length of the uncompressed record payload |
| 12     | 4B    | `entry_count`       | `uint32_t` number of records in the payload               |

The header is followed immediately by the stored payload: the codec output when
`compressor_id != 0`, otherwise the plain payload. Each block carries its codec
id, so readers resolve the codec from the block header without needing a data
file footer. A block with `compressor_id = 0` stores an uncompressed payload
whose length equals `uncompressed_size`.

### Block payload

The uncompressed payload is a concatenation of whole key/value records with no
padding or per-block index:

```
+---------------+-----------+----------------+-------------+
| key_len (2B)  | key_bytes | value_len (4B) | value_bytes |
+---------------+-----------+----------------+-------------+
```

| Field         | Width       | Description                             |
| ------------- | ----------- | --------------------------------------- |
| `key_len`     | 2B          | `uint16_t` byte length of `key_bytes`   |
| `key_bytes`   | `key_len`   | User key                                |
| `value_len`   | 4B          | `uint32_t` byte length of `value_bytes` |
| `value_bytes` | `value_len` | Raw value bytes                         |

- `key_len` is limited to `UINT16_MAX`; `value_len` is limited to `UINT32_MAX`.
- `entry_count` must equal the number of records parsed from the payload.
- `uncompressed_size` is the byte length of the concatenated records and is
  bounded by `kMaxDataBlockSize` (4 MiB). The builder's default target size is
  `kDefaultDataBlockSize` (16 KiB), including the 16-byte header.
- An index slot's `block_offset` points at the block header and its
  `block_size` is the total stored size (header plus stored payload, also
  returned by `DataBlockBuilder::total_size()`). The slot's `entry_offset` is
  the record's `in_block_offset` inside the uncompressed payload, i.e. the
  block-local offset of its `key_len` field; `DataBlockReader::find_offset()`
  resolves it.
- `DataBlockReader` validates the CRC, resolves the codec from `compressor_id`
  and decompresses when it is non-zero, parses all records, and exposes them in
  order. It provides key binary search (`lower_bound()`), offset lookup
  (`find_offset()`), and a bidirectional `Iterator` over its entries.

### Data summary and footer

`-data.andb` ends with a data summary and a 28-byte footer, analogous to the
index file:

```
[data blocks ...][data summary][footer]
```

The data summary has the same entry layout as the index summary, but each entry
maps a block's greatest key to the block's absolute `block_offset` and stored
`stored_size` in `-data.andb`. The footer is:

| Offset | Width | Field            | Description                                           |
| ------ | ----- | ---------------- | ----------------------------------------------------- |
| 0      | 4B    | `magic`          | ASCII `ANDD`                                          |
| 4      | 4B    | `version`        | Currently `2`                                         |
| 8      | 8B    | `summary_offset` | Absolute byte offset of the data summary body         |
| 16     | 4B    | `summary_size`   | Data summary body byte length                         |
| 20     | 4B    | `compressor_id`  | Block codec id recorded by the writer; `0` = verbatim |
| 24     | 4B    | `block_count`    | Number of data blocks, equal to summary entry count   |

`DataReader` loads the summary on open and uses it to locate blocks for
`DataReaderIterator`; `DataWriter` records each block's last key before
resetting the block builder.

---

## 6. vLog Files

A vLog file is a plain concatenation of self-contained vLog entries. There is
**no file header, no file footer, and no file-level framing**. Encode/decode
lives in `src/sstable/vlog.h` (`encode_vlog` / `parse_vlog`). A blob index slot
addresses one complete encoded entry by `(file_id, record_offset, record_size)`.

### vLog entry

```
 +------------+----------------+-----------+---------------------+---------------+-----------+-----------------+-------------+
 | crc32 (4B) | timestamp (8B) | type (1B) | compressor::id (4B) | key_size (2B) | key_bytes | value_size (4B) | value_bytes |
 +------------+----------------+-----------+---------------------+---------------+-----------+-----------------+-------------+
              |<------------------------------------------- CRC-covered region --------------------------------------------->|
```

The `value_size` and `value_bytes` fields are present only for non-tombstone
entries.

| Field           | Width        | Description                                                               |
| --------------- | ------------ | ------------------------------------------------------------------------- |
| `crc32`         | 4B           | Masked CRC32 over every byte after this field                             |
| `timestamp`     | 8B           | `uint64_t`, entry timestamp                                               |
| `type`          | 1B           | `EntryType` (`0x0` tombstone, `0x1` inline, `0x2` blob, `0x3` compressed) |
| `compressor_id` | 4B           | `Compressor::id` of the stored value; `0x0` = verbatim                    |
| `key_size`      | 2B           | `uint16_t`, byte length of `key_bytes`                                    |
| `key_bytes`     | `key_size`   | User key                                                                  |
| `value_size`    | 4B           | `uint32_t`, byte length of `value_bytes` (omitted for tombstones)         |
| `value_bytes`   | `value_size` | Raw value, or compressed value bytes when `compressor_id != 0x0`          |

Notes:

- `parse_vlog` parses exactly one entry from the supplied view and rejects
  trailing bytes.
- Tombstone entries omit `value_size` and `value_bytes`; their encoded size is
  `17 + 2 + key_size`.
- Non-tombstone entries are
  `17 + 2 + key_size + 4 + value_size` bytes.
- `key_size` is limited to `UINT16_MAX` and `value_size` to `UINT32_MAX`.
- `encode_vlog` compresses the value when an active compressor is configured and
  the compressed form is strictly smaller; otherwise the value is stored
  verbatim with `compressor_id = 0`.
- If `compressor_id != 0`, `value_size` and `value_bytes` describe the stored
  compressed payload and the CRC covers those stored bytes. `parse_vlog` resolves
  the codec by id, reads the uncompressed length from the codec, and decompresses
  the value.
- Entries are concatenated with no padding. A reader walks a vLog file by
  decoding one entry and advancing by its encoded length.

---
