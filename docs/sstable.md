# AnchorDB SSTable Format

This document is the reference specification for AnchorDB's two-file SSTable
format (`-index.andb` and `-data.andb`), the associated vLog record format, and
the in-memory block formats exposed by the `IndexBlock`, `DataBlock`, and
`Summary` components.

It covers:

- the on-disk layout, validation rules, and checksums of every region;
- how `TableWriter`, `DataWriter`, and `IndexWriter` build tables;
- how `TableReader`, `IndexReader`, `DataReader`, and the block readers read them;
- how per-block compression ids resolve through `CompressorRegistry`;
- tombstone and blob handling across data, index, and vLog files.

Implementation lives in `src/sstable/`; the codec registry lives in
`src/util/compressor_registry.h`. Current format versions are
`kIndexFormatVersion = 1` and `kDataFormatVersion = 1`.

## Conventions

- All fixed-width integers are **little-endian** (`encode_fixed_16/32/64` in
  `src/util/coding.h`).
- `varint` means unsigned LEB128 (little-endian base-128, 7 data bits per byte,
  MSB is the continuation flag).
- Sizes are byte counts. Offsets are absolute within the named file unless
  explicitly described as block-local, body-local, or summary-local.
- Checksums use the masked CRC32 helpers in `src/util/crc32.h`:
  the raw CRC32 is rotated and mixed with `k_mask_delta`, then stored as a
  little-endian `uint32_t`.
- Keys stored in index blocks and summary entries are **user keys**.
  Timestamps are stored separately with each index entry.
- `EntryType` is a single byte:

  | Value  | Name        | Meaning                                                  |
  | ------ | ----------- | -------------------------------------------------------- |
  | `0x00` | `Tombstone` | Key deletion marker; exists only in an index block       |
  | `0x01` | `Inline`    | Value stored inline in `-data.andb`                      |
  | `0x02` | `Blob`      | `-data.andb` record whose value bytes are a `BlobHandle` |

  `EntryType::Compressed` is not part of this format. Compression is recorded
  separately by `compressor_id` in the block/vLog headers, never as an entry
  type.

- `CompressorType` is an `enum class : uint8_t`:

  | Value  | Name     |
  | ------ | -------- |
  | `0x00` | `None`   |
  | `0x01` | `Snappy` |
  | `0x02` | `Zstd`   |
  | `0x03` | `Lz4`    |
  | `0x04` | `Zlib`   |

- `FilterType` is an `enum class : uint8_t`:

  | Value  | Name     |
  | ------ | -------- |
  | `0x00` | `None`   |
  | `0x01` | `Bloom`  |
  | `0x02` | `Cuckoo` |
  | `0x03` | `Ribbon` |

- `Compressor::id` and `Filter::id` are stored as `uint8_t` and take the
  numeric value of `CompressorType` / `FilterType`.
- Tombstones are index-only. A tombstone is never written to `-data.andb` and
  never written to a vLog file. When a reader finds a tombstone index entry it
  returns the tombstone directly from the index without reading a data block or
  vLog record.

### Compression and the codec registry

Compression is recorded by an on-disk `compressor_id` byte, never by changing
the entry type:

- `compressor_id == 0x0` means the stored bytes are verbatim (uncompressed).
- A non-zero `compressor_id` is the `Compressor::id` (normally the numeric
  `CompressorType` value) of the codec that produced the stored bytes.
- Writers attempt compression only when a compressor is configured with a
  non-zero id and complete function pointers. If compression succeeds but does
  not make the payload **strictly smaller**, the writer stores the original
  bytes verbatim and records `compressor_id = 0x0`. Compression failures are
  reported as I/O errors.
- Readers never select codecs from local options or build configuration; they
  resolve every non-zero on-disk id through a non-owning
  `CompressorRegistry*`. If the id is not registered (or the registered entry
  is incomplete), the reader returns `Status::corruption("... compressor
unavailable ...")`.

`CompressorRegistry` is owned by the upper layer (the DB) and borrowed by
readers:

- Construction pre-registers all available built-in compressors (Snappy, Zstd,
  LZ4, Zlib); codecs compiled out of the build are omitted.
- `add(const Compressor&)` registers a custom compressor and replaces an
  existing entry with the same id. There is intentionally no removal API.
- `find(uint8_t id)` returns a copy of the registered `Compressor`, or a
  disabled `Compressor{}` (id `0`, null function pointers) when no implementation
  is available. `contains(id)` reports availability directly.
- The compressor vector is protected by a `std::mutex`; the compression level is
  a separate `std::atomic<int>`. Lookups return copies, so concurrent additions
  cannot invalidate a caller's codec. Compression level affects only
  `compress()`; decompression does not require the original level.

Compression applies only to the payloads listed below:

| Region                                 | Compression                                               |
| -------------------------------------- | --------------------------------------------------------- |
| Index block body                       | Per block, framed by a 1-byte `compressor_id` header      |
| Data block body                        | Per block, framed by the 20-byte data block header        |
| vLog value bytes                       | Per entry, indicated by the vLog header's `compressor_id` |
| Summary, filter, file headers, footers | Never compressed                                          |

### File overview

| File / region | Contents                                                                |
| ------------- | ----------------------------------------------------------------------- |
| `-index.andb` | Framed index blocks, summary, filter, footer                            |
| `-data.andb`  | 8-byte file header followed by optionally compressed framed data blocks |
| vLog files    | Concatenated self-contained vLog entries; no file header or footer      |

---

## 1. Index File

The index is a single file containing four regions in order:

1. **Index blocks** starting at offset 0, written back-to-back.
2. **Summary** at `summary_offset` with length `summary_size`.
3. **Filter** at `filter_offset` with length `filter_size`.
4. **Footer** as the final 52 bytes of the file.

```
offset 0
+-------------------------------------------------------------------+
| Index block frames (variable number, variable stored sizes)       |
|   each frame = compressor_id(1B) + stored IndexBlock body         |
+-------------------------------------------------------------------+
| Summary (summary_size bytes)                                      |
+-------------------------------------------------------------------+
| Filter (filter_size bytes, empty when disabled)                   |
+-------------------------------------------------------------------+
| Footer (52 bytes)                                                 |
+-------------------------------------------------------------------+
```

### Index footer (52 bytes)

| Offset | Width | Field            | Description                                                                            |
| ------ | ----- | ---------------- | -------------------------------------------------------------------------------------- |
| 0      | 4B    | `magic`          | ASCII `ANDI`                                                                           |
| 4      | 1B    | `version`        | Currently `1`                                                                          |
| 5      | 1B    | `compressor_id`  | Configured `CompressorType` for index blocks; per-block headers carry the actual codec |
| 6      | 1B    | `filter_id`      | `FilterType` for the filter section; `0x0` = no filter                                 |
| 7      | 1B    | `reserved`       | Reserved; written as `0`                                                               |
| 8      | 8B    | `summary_offset` | Absolute byte offset of the summary body                                               |
| 16     | 8B    | `summary_size`   | Summary body byte length                                                               |
| 24     | 8B    | `filter_offset`  | Absolute byte offset of the filter body                                                |
| 32     | 8B    | `filter_size`    | Filter body byte length; `0` when disabled                                             |
| 40     | 4B    | `block_count`    | Number of index blocks; equals the summary entry count                                 |
| 44     | 4B    | `key_count`      | Number of distinct user keys fed to the filter                                         |
| 48     | 4B    | `crc32`          | Masked CRC32 over footer bytes `[0 .. 48)`                                             |

Index block locators, summary offsets/sizes, and filter offsets/sizes are all
64-bit on disk. The index footer has no `block_size` field: index blocks are
variable-sized, and each block's stored size comes from its summary entry.

`IndexReader` (`src/sstable/index_reader.{h,cc}`) validates the footer CRC,
magic, version, and metadata ranges; reads the summary and, when enabled, the
filter; and validates that every summary entry falls inside the index-blocks
region _before_ the summary. The footer's `compressor_id` is retained as
metadata for the configured codec; the reader does **not** require that codec
at open time, because individual blocks may have fallen back to uncompressed
storage. Index blocks are read lazily using each summary entry's `block_offset`
and `stored_size`:

1. Read `stored_size` bytes, which contain `[1B compressor_id][stored body]`.
2. If `compressor_id == 0`, parse the body directly.
3. Otherwise resolve the codec with `compressor_registry_->find(compressor_id)`.
   A disabled result means the compressor is unavailable and yields corruption;
   otherwise read the uncompressed length and decompress into a scratch buffer.
4. Pass the uncompressed body to `IndexBlockReader`.

`IndexReader` also owns index-block caching and both synchronous and batched
index lookups when constructed with a borrowed `BlockCache*`, `table_id`, and
`BatchReader*`:

- `read_block(block_index, pin, scratch, out)` performs cache lookup, raw frame
  read, registry decompression, and cache insertion.
- `lookup(key, entry)` runs filter → summary → index-block → exact-entry
  matching synchronously.
- `prepare_lookup(key)` checks the filter and summary, returns immediately on a
  `BlockCache` hit, or stages the raw index-block read in `BatchReader`.
  `resolve_lookup(key, entry)` validates completion, decompresses, caches, and
  returns the matching `IndexBlockEntry`.
- `lookup_pending()`, `lookup_completed()`, and `abort_lookup()` expose and
  control the single in-flight async lookup.

The registry, block-cache, and batch-reader pointers are supplied by the caller
and are non-owning. `IndexReader` keeps them for its lifetime.

### Index writer / reader flow

- `IndexWriter` adds entries to the current `IndexBlockBuilder` and keys to the
  filter builder.
- When the block is full it finishes the block and, when `compressor_id != 0x0`,
  tries to compress the whole block body. If the compressed result is not
  strictly smaller, the block is stored verbatim. Each block frame is
  `compressor_id(1B) + stored body`, where the header id is the active codec id
  when compressed and `0x0` when stored verbatim. The summary records the
  block's last key and framed stored size (`1 + stored_body_size`), and the
  frame is appended to `-index.andb`.
- `finish()` flushes the trailing non-empty block, appends the summary body and
  the filter body **uncompressed**, then writes the 52-byte footer (recording
  the configured compressor id, filter id, metadata offsets, counts, and CRC).
- Only index block bodies are compressed. Summary and filter bodies are always
  written verbatim and are never independently compressed.
- On read, `IndexReader` and `DataReader` both use the per-block header id;
  the summary's `stored_size` always includes the 1-byte header.

---

## 2. Index Block

An index block is a self-contained body stored inside `-index.andb`. Index
blocks are written back-to-back. Layout and code live in
`src/sstable/index_block.{h,cc}`.

```
offset 0
+-------------------------------------------------------------------+
| Entries Region (variable size, sequential from offset 0)          |
|   entry[0]                                                        |
|   entry[1]                                                        |
|   ...                                                             |
|   entry[N-1]                                                      |
+-------------------------------------------------------------------+
| Offset Array (4 * N bytes)                                        |
|   offset[0]   : uint32_t (block-local byte offset of entry[0])    |
|   offset[1]   : uint32_t (block-local byte offset of entry[1])    |
|   ...                                                             |
|   offset[N-1] : uint32_t (block-local byte offset of entry[N-1])  |
+-------------------------------------------------------------------+
| Footer (8 bytes, fixed at end of the block)                       |
|   slot_count : uint32_t (N)                                       |
|   crc32      : uint32_t (masked CRC32 over bytes [0 .. end - 4))  |
+-------------------------------------------------------------------+
```

### Index block entry

Entries are stored sequentially from offset `0`. There is no padding between
entries. Fields appear in this exact order:

```
+-------------------+-----------+----------+---------------+-----------------------------+---------------------------+---------------------------+
| key_len(varint32) | key_bytes | type(1B) | timestamp(8B) | data_block_offset(varint64) | data_block_size(varint64) | data_slot_index(varint32) |
+-------------------+-----------+----------+---------------+-----------------------------+---------------------------+---------------------------+
```

| Field               | Encoding    | Description                                             |
| ------------------- | ----------- | ------------------------------------------------------- |
| `key_len`           | `varint32`  | Byte length of `key_bytes`                              |
| `key_bytes`         | raw bytes   | User key                                                |
| `type`              | `uint8_t`   | `EntryType` (`Tombstone`, `Inline`, or `Blob`)          |
| `timestamp`         | 8B fixed LE | Entry version timestamp                                 |
| `data_block_offset` | `varint64`  | Absolute offset in `-data.andb` of the referenced block |
| `data_block_size`   | `varint64`  | Stored byte length of the referenced data block         |
| `data_slot_index`   | `varint32`  | Entry index inside the referenced data block            |

Interpretation by `type`:

- **Inline:** the locator fields address a data block in `-data.andb` and the
  exact record inside that block. The data record's `value_bytes` are the
  inline value.
- **Blob:** the locator fields address the data block record for the key. That
  record's `value_bytes` contain an encoded `BlobHandle`:
  `file_id(varint64)`, `offset(varint64)`, `size(varint64)`, identifying the
  complete vLog record.
- **Tombstone:** index-only. `IndexWriter` writes `data_block_offset = 0`,
  `data_block_size = 0`, and `data_slot_index = 0`. No data block record or
  vLog record exists for the tombstone. The reader returns the tombstone
  directly from the index entry using its `type` and `timestamp`.

`data_slot_index` is the zero-based slot index in the target data block's
offset array, allowing direct entry retrieval without scanning the block.

### Offset array

The entries region is followed immediately by an array of `N` little-endian
`uint32_t` block-local offsets. `offset[i]` points at the first byte of
entry `i` (the `key_len` field). The first offset is always `0`; offsets are
strictly increasing and always point inside the entries region.

### Index block footer (8 bytes)

| Offset     | Width | Field        | Description                                                       |
| ---------- | ----- | ------------ | ----------------------------------------------------------------- |
| `size - 8` | 4B    | `slot_count` | Number of entries in the block (`N`)                              |
| `size - 4` | 4B    | `crc32`      | Masked CRC32 over bytes `[0 .. size - 4)`, including `slot_count` |

### Reader behavior and validation

`IndexBlockReader` validates:

- block size is at least 8 bytes;
- footer CRC matches the masked CRC32 of bytes before the CRC field;
- the offset array fits before the footer and `slot_count` is consistent;
- an empty block has no extra entries bytes;
- offsets are strictly increasing, start at `0`, and remain inside the entries
  region;
- every entry decodes exactly within its `[offset[i], offset[i+1])` span
  (the last entry ends at the start of the offset array).

Binary search (`lower_bound`) uses the offset array to jump to the midpoint
entry, reads the key directly from the entries region, and compares it against
the target using the configured `Comparator`. Entries are decoded on demand;
the block is never materialized into an in-memory vector.

### Iterator value encoding (in-memory only)

`IndexBlockReader::new_iterator()` exposes each entry's metadata as a compact
encoded value (not stored in this form on disk):

```
+-----------+---------------+-----------------------------+---------------------------+---------------------------+
| type(1B) | timestamp(8B) | data_block_offset(varint64) | data_block_size(varint64) | data_slot_index(varint32) |
+-----------+---------------+-----------------------------+---------------------------+---------------------------+
```

### Sizing and constraints

| Constant                 | Value   | Meaning                          |
| ------------------------ | ------- | -------------------------------- |
| `kDefaultIndexBlockSize` | 4096 B  | Default index-block capacity     |
| `kIndexBlockAlignment`   | 4096 B  | Alignment constant               |
| `kMinIndexBlockSize`     | 4096 B  | Minimum rounded index-block size |
| `kMaxIndexBlockSize`     | 65536 B | Maximum index-block size         |
| `kIndexBlockFooterSize`  | 8 B     | Fixed footer size                |

- The builder treats its configured block size as the maximum encoded block
  size. It checks `entries_size + new_entry_size + 4 * new_count + 8 <= block_size`.
- When an entry would overflow the block, the current non-empty block is
  sealed and the caller flushes it before retrying on a fresh block.
- `check_addable`-style constraints limit each key to the builder's
  `max_key_size`.
- On disk each block is framed by a 1-byte `compressor_id` header followed by
  the stored body (compressed or raw). The summary stores the framed stored
  size (`1 + body`). The file footer still records the configured compressor id,
  while readers use the per-block header to decide whether to decompress.

---

## 3. Summary

The summary is a section inside `-index.andb`. It maps the last key of each
index block to that block's location and stored size. There is no per-data-file
summary. Layout and code live in `src/sstable/summary.{h,cc}`.

```
summary offset 0
+--------------------------------------------------------------------+
| Entries Region (variable size, sequential from offset 0)           |
|   entry[0]                                                         |
|   entry[1]                                                         |
|   ...                                                              |
|   entry[K-1]                                                       |
+--------------------------------------------------------------------+
| Offset Array (4 * K bytes)                                         |
|   offset[0]   : uint32_t (summary-local byte offset of entry[0])   |
|   offset[1]   : uint32_t (summary-local byte offset of entry[1])   |
|   ...                                                              |
|   offset[K-1] : uint32_t (summary-local byte offset of entry[K-1]) |
+--------------------------------------------------------------------+
| Trailer (8 bytes, fixed at end of summary body)                    |
|   entry_count : uint32_t (K, matches footer's block_count)         |
|   crc32       : uint32_t (masked CRC32 over bytes [0 .. end - 4))  |
+--------------------------------------------------------------------+
```

### Summary entry

Entries are sequential from summary offset `0`. Fields appear in this exact
order:

```
+-------------------+-----------+------------------------+-----------------------+
| key_len(varint32) | key_bytes | block_offset(varint64) | stored_size(varint64) |
+-------------------+-----------+------------------------+-----------------------+
```

| Field          | Encoding   | Description                                                     |
| -------------- | ---------- | --------------------------------------------------------------- |
| `key_len`      | `varint32` | Byte length of `key_bytes`                                      |
| `key_bytes`    | raw bytes  | Greatest user key in the referenced index block                 |
| `block_offset` | `varint64` | Absolute byte offset of the index block inside `-index.andb`    |
| `stored_size`  | `varint64` | On-disk byte length of the stored index block at `block_offset` |

### Summary offset array and trailer

- The offset array has `K` little-endian `uint32_t` entries.
  `offset[i]` is the summary-local byte offset of summary entry `i`. The first
  offset is `0`; offsets are strictly increasing and stay inside the entries
  region.
- The 8-byte trailer contains `entry_count` (`K`, `uint32_t`) followed by a
  masked `crc32` over summary bytes `[0 .. size - 4)`.
- `K` matches the index footer's `block_count`.

### Reader behavior

`SummaryReader` validates the CRC, trailer, offset array, and entry boundaries.
It does not load all entries into a `std::vector`: `lower_bound(target)`
binary-searches via the offset array, reading the midpoint key directly from
the entries region. `entry(index)` decodes the exact entry at the selected
offset-array index, returning its key, `block_offset`, and `stored_size`.
`seek(target, ...)` returns the first entry whose key is `>= target`.

`SummaryReader::new_iterator()` exposes summaries as an `Iterator`; its
`value()` encodes `block_offset(varint64)` followed by
`stored_size(varint64)`.

---

## 4. Filter

The filter is a body-only section inside `-index.andb` with no header or
trailer. It stores one membership filter for the whole table, built from the
distinct user keys in ascending order (consecutive duplicates dropped). Layout
and code live in `src/sstable/filter.{h,cc}`.

```
+----------------------------------------------------------+
| filter bytes produced by Filter::create()                |
+----------------------------------------------------------+
```

Footer metadata:

| Field         | Description                                       |
| ------------- | ------------------------------------------------- |
| `filter_id`   | `FilterType` (`uint8_t`); `0x0` means no filter   |
| `key_count`   | Number of distinct user keys fed to the filter    |
| `filter_size` | Byte length of the filter body; `0` when disabled |

Notes:

- Filter algorithms report their identity through `Filter::id`, whose numeric
  value comes from `FilterType`.
- `FilterReader` receives `filter_data`, `filter_id`, and `key_count` from the
  footer. It is valid only when the configured filter id matches the footer id
  and the filter provides `key_may_match`.
- An invalid or mismatched filter is treated conservatively (`key_may_match`
  returns true).
- `key_count == 0` proves absence for every key; a non-empty count with no
  filter bytes falls back to conservative `true`.
- The filter section is never compressed.

---

## 5. Data File

`-data.andb` starts with an 8-byte file header and then contains data blocks
written one after another. There is no data summary and no data footer. Layout
and code live in `src/sstable/data_block.{h,cc}`, `src/sstable/data_writer.{h,cc}`,
and `data_writer.h`'s `validate_data_file_header()`.

### Data file header (8 bytes)

| Offset | Width | Field      | Description                    |
| ------ | ----- | ---------- | ------------------------------ |
| 0      | 4B    | `magic`    | ASCII `ANDD`                   |
| 4      | 1B    | `version`  | Currently `1`                  |
| 5      | 3B    | `reserved` | Reserved; written as `0, 0, 0` |

`validate_data_file_header()` checks that the header is at least 8 bytes, the
magic is `ANDD`, and the version matches `kDataFormatVersion`.

### Data block frame

Each data block is written as a 20-byte block header followed by its stored body:

```
+-------------------+--------------+----------------------------+----------------------+
| compressor_id(1B) | reserved(3B) | uncompressed_body_size(8B) | stored_body_size(8B) |
+-------------------+--------------+----------------------------+----------------------+
| stored body bytes (stored_body_size bytes)                                           |
+--------------------------------------------------------------------------------------+
```

| Field                    | Width | Description                                               |
| ------------------------ | ----- | --------------------------------------------------------- |
| `compressor_id`          | 1B    | `CompressorType`; `0x0` means body is stored verbatim     |
| `reserved`               | 3B    | Reserved; written as `0, 0, 0`                            |
| `uncompressed_body_size` | 8B    | `uint64_t` byte length of the uncompressed DataBlock body |
| `stored_body_size`       | 8B    | `uint64_t` byte length of the stored body bytes           |

`DataWriter` writes the file header first. For each block produced by
`DataBlockBuilder::finish()`:

- If a compressor is configured with a non-zero id and complete function
  pointers, the writer compresses the whole uncompressed body.
- If compression succeeds and `compressed.size() < uncompressed.size()`, the
  stored body is the compressed bytes and the header `compressor_id` is the
  active compressor id.
- If compression does not shrink the body, the stored body is the uncompressed
  body verbatim and the header `compressor_id` is `0x0`.
- If no compressor is configured (`id == 0x0`), the body is stored verbatim with
  `compressor_id = 0x0`.
- A compression function returning `false` fails the flush with
  `Status::io_error("DataWriter: block compression failed")`.
- `uncompressed_body_size` always describes the uncompressed DataBlock body,
  while `stored_body_size` describes the bytes actually written after the
  block header.
- The block header is written by `DataWriter`, not by `DataBlockBuilder`.

Blocks are written back-to-back after the 8-byte file header. There is no
file-level count, no summary, and no footer; readers locate blocks through
index entries and summary metadata.

### Data block body

The uncompressed body is produced by `DataBlockBuilder` and validated by
`DataBlockReader`. Its layout is:

```
body offset 0
+-------------------------------------------------------------------+
| Entries Region (variable size, sequential from body offset 0)     |
|   entry[0]                                                        |
|   entry[1]                                                        |
|   ...                                                             |
|   entry[M-1]                                                      |
+-------------------------------------------------------------------+
| Offset Array (4 * M bytes)                                        |
|   offset[0]   : uint32_t (body-local byte offset of entry[0])     |
|   offset[1]   : uint32_t (body-local byte offset of entry[1])     |
|   ...                                                             |
|   offset[M-1] : uint32_t (body-local byte offset of entry[M-1])   |
+-------------------------------------------------------------------+
| Inner Trailer (4 bytes, fixed at end of uncompressed body)        |
|   slot_count : uint32_t (M)                                       |
+-------------------------------------------------------------------+
```

### Data block entry

Entries are sequential from body offset `0`, with no padding. Fields appear in
this exact order:

```
+-------------------+-----------+---------------------+-------------+
| key_len(varint32) | key_bytes | value_len(varint64) | value_bytes |
+-------------------+-----------+---------------------+-------------+
```

| Field         | Encoding   | Description                          |
| ------------- | ---------- | ------------------------------------ |
| `key_len`     | `varint32` | Byte length of `key_bytes`           |
| `key_bytes`   | raw bytes  | User key                             |
| `value_len`   | `varint64` | Byte length of `value_bytes`         |
| `value_bytes` | raw bytes  | Inline value or encoded `BlobHandle` |

For a Blob entry, `value_bytes` encodes `BlobHandle` as three consecutive
`varint64` values in this order:

```
+--------------------+-------------------+-----------------+
| file_id (varint64) | offset (varint64) | size (varint64) |
+--------------------+-------------------+-----------------+
```

`file_id` identifies the vLog file, `offset` is the byte offset of the complete
vLog record, and `size` is the complete stored record size. The struct
`BlobHandle { uint64_t file_id; uint64_t offset; uint64_t size; }` is declared
in `src/sstable/data_block.h`.

Tombstones are not present in data blocks. They exist only in index blocks.

### Data block offset array and inner trailer

- `M` is `slot_count`, stored in the final 4 bytes of the uncompressed body.
- The offset array contains `M` little-endian `uint32_t` values immediately
  before the inner trailer. Each offset is body-local and points at the
  `key_len` field of entry `i`.
- The first offset is `0`; offsets are strictly increasing and stay inside the
  entries region. Every entry must occupy exactly the span between its offset
  and the next offset (or the start of the offset array for the last entry).

### Data block reader behavior

`DataBlockReader` validates the 4-byte inner trailer, offset array, and every
entry boundary. It does not materialize all entries into a vector.

- `lower_bound(target, cmp)` binary-searches through the offset array, reading
  the midpoint key directly from the entries region and comparing with `cmp`.
- `entry(index)` reads the exact entry at offset-array index `index`.
- `decode_blob(value, &handle)` decodes the three-varint `BlobHandle` payload.
  `blob_entry(index, &handle)` combines exact entry lookup with blob decoding.
- `new_iterator()` iterates entries in key order with `key()` returning the
  user key and `value()` returning raw `value_bytes`.
- The outer frame's `compressor_id`, sizes, data-file bounds, caching, and
  decompression are handled by `DataReader` (using its borrowed `BlockCache*`
  and `CompressorRegistry*`), not by `DataBlockReader`; `DataBlockReader` only
  reads an uncompressed DataBlock body.

`DataReader` (`src/sstable/data_reader.{h,cc}`) owns the data-file header
validation, the data `RandFile`, and both access paths:

- `get(key, locator, value)` reads or pins the data block synchronously,
  validates its slot/key through `DataBlockReader`, and copies the raw record
  value bytes into `value`.
- `prepare_read(locator)` checks `BlockCache` under `{table_id, block_offset,
Data}` and otherwise stages a raw block read in the borrowed `BatchReader`.
  `resolve_read(key, value)` validates completion, decompresses, caches, and
  extracts the record value through `DataBlockReader`.
- `read_pending()`, `read_completed()`, and `abort_read()` expose and control
  the single in-flight async read.

`DataReader` returns the raw stored value bytes; blob-handle decoding is done by
`TableReader` because it depends on the index entry type.

| Constant                     | Value     | Meaning                            |
| ---------------------------- | --------- | ---------------------------------- |
| `kDefaultDataBlockSize`      | 16384 B   | Default data-block target capacity |
| `kMaxDataBlockSize`          | 4194304 B | Maximum data-block body size       |
| `kDataBlockHeaderSize`       | 20 B      | Outer block header size            |
| `kDataBlockInnerTrailerSize` | 4 B       | Inner `slot_count` trailer size    |

The builder treats its configured block size as the maximum encoded body size
and includes the offset array and 4-byte inner trailer in the capacity check.
When an entry does not fit in a non-empty block, the block builder seals the
current block; `DataWriter::add_inline`/`add_blob` flushes that block and retries
the entry in a fresh block. An entry that cannot fit even in an empty block
fails with `Status::invalid_argument`.

---

## 6. vLog Files

A vLog file is a plain concatenation of self-contained vLog entries. There is
no file header, no file footer, and no file-level framing. Encode/decode lives
in `src/sstable/vlog.h` (`encode_vlog` / `parse_vlog`). A Blob's `BlobHandle`
addresses one complete encoded entry by `(file_id, offset, size)`.

### vLog entry

```
+------------+----------------+-----------+-------------------+--------------------+-----------+----------------------+-------------+
| crc32 (4B) | timestamp (8B) | type (1B) | compressor_id(1B) | key_size(varint32) | key_bytes | value_size(varint64) | value_bytes |
+------------+----------------+-----------+-------------------+--------------------+-----------+----------------------+-------------+
             |<--------------------------------------- CRC-covered region --------------------------------------------------------->|
```

| Field           | Width        | Description                                                                    |
| --------------- | ------------ | ------------------------------------------------------------------------------ |
| `crc32`         | 4B           | Masked CRC32 over every byte from `timestamp` through the end of `value_bytes` |
| `timestamp`     | 8B           | `uint64_t`, entry timestamp                                                    |
| `type`          | 1B           | `EntryType`; tombstones are rejected in vLog entries                           |
| `compressor_id` | 1B           | `Compressor::id` of the stored value; `0x0` = verbatim                         |
| `key_size`      | `varint32`   | Byte length of `key_bytes`                                                     |
| `key_bytes`     | `key_size`   | User key                                                                       |
| `value_size`    | `varint64`   | Byte length of `value_bytes`                                                   |
| `value_bytes`   | `value_size` | Raw value, or compressed value bytes when `compressor_id != 0x0`               |

Notes:

- The fixed portion of the entry header is 14 bytes:
  `crc32 (4) + timestamp (8) + type (1) + compressor_id (1)`.
- `key_size` and `value_size` are variable-length encodings, so a minimum
  entry is 16 bytes before key/value bytes are counted.
- `crc32` is computed over the bytes starting at `timestamp` and ending at the
  final byte of `value_bytes`; it does not cover the `crc32` field itself.
- `parse_vlog` parses exactly one entry from the supplied view and rejects
  trailing bytes.
- `encode_vlog` rejects `EntryType::Tombstone`; tombstones are index-only and
  have no vLog entry. `parse_vlog` also rejects a tombstone type as corruption.
- `encode_vlog` keeps its `const Compressor&` signature: the upper layer chooses
  the compressor and level. It compresses non-empty `value_bytes` when a
  compressor with non-zero `id` and a `compress` function is supplied. If the
  compressed result is strictly smaller, the compressed bytes are stored and
  `compressor_id` is set to the compressor id; otherwise the value is stored
  verbatim and `compressor_id = 0`. A compression failure returns
  `Status::io_error`; a disabled or null compressor simply stores the value
  verbatim.
- When `compressor_id != 0`, `value_size` and `value_bytes` describe the stored
  compressed payload and the CRC covers those stored bytes. `parse_vlog` takes
  a non-owning `const CompressorRegistry*`: `compressor_id == 0` copies the
  stored value verbatim; otherwise it resolves the codec with
  `compressor_registry->find(compressor_id)`. If no complete implementation is
  registered for that id, parsing fails with
  `Status::corruption("parse_vlog: vlog entry unsupported compression codec")`.
  Otherwise the reader obtains the uncompressed length and decompresses the
  value; malformed lengths or decompression failures return corruption.
- `parse_vlog` requires the exact CRC, a valid non-tombstone entry type, exact
  key/value boundary decoding, and no trailing bytes.
- Entries are concatenated with no padding. A reader walks a vLog file by
  decoding one entry and advancing by its encoded length.

---

## 7. Table Writer and Table Reader Pipeline

### TableWriter

`TableWriter` (`src/sstable/table_writer.{h,cc}`) orchestrates one `DataWriter`
for `-data.andb` and one `IndexWriter` for `-index.andb`:

- **Constructor:** validates the `Env` and filenames, then creates
  `DataWriter` followed by `IndexWriter`. If index creation fails after the
  data file was created, the writer is unusable and destruction via `abort()`
  removes any partially created files.
- **Ordering contract:** entries must be added with user keys in ascending
  comparator order. For equal keys, timestamps must be non-increasing; violating
  either rule sets `Status::invalid_argument` and makes subsequent adds no-ops.
- **Inline / Blob entries:** `add_inline()` and `add_blob()` write the record
  through `DataWriter`. If that write flushes an older full data block, the
  previously buffered index entries for that block are emitted with the block's
  fixed `last_block_offset` and `last_block_size`. The current entry is then
  buffered in `PendingEntry` with its slot index.
- **Tombstone entries:** tombstones are index-only. If no data entries are
  pending, the tombstone index entry is written immediately with zero locator
  fields; otherwise it is queued behind pending entries so index order is kept.
- **Metadata tracking:** `note_entry_()` maintains `entry_count`, smallest and
  largest user keys, min/max timestamp, and the last key/timestamp used for
  ordering checks.
- **Finish:** flushes pending data via `DataWriter::flush()`, emits pending index
  entries against the last data block location, finishes `DataWriter`
  (sync/close), then finishes `IndexWriter` (flush trailing block, summary,
  filter, footer, sync/close).
- **Abort:** destroys both writers (closing files) and removes the data/index
  files created by this writer.

### TableReader

`TableReader` (`src/sstable/table_reader.{h,cc}`) is the coordination layer
over a borrowed `BlockCache*`, `VlogReaderCache*`, `CompressorRegistry*`, and
optional `BatchReader*`. It owns an `IndexReader` and a `DataReader`, each of
which handles its own file validation, block framing/decompression, caching, and
single-flight batched block read:

- **Open:** constructs `DataReader` (validates the data file header) and
  `IndexReader` (validates the index footer CRC/magic/version, loads the summary
  and optional filter, and checks every summary locator lies in range).
- **Sync lookup `get()`:** delegates filter/summary/index-entry matching to
  `IndexReader::lookup()`, then resolves the value:
  - **Tombstone:** returned directly from the index entry without data/vLog I/O.
  - **Inline:** `DataReader::get()` returns the raw record value bytes.
  - **Blob:** `DataReader::get()` returns the encoded `BlobHandle` payload,
    which `TableReader` decodes with `DataBlockReader::decode_blob()`, reads
    through `VlogReaderCache`, parses with
    `parse_vlog(record, compressor_registry_, &parsed)`, and verifies the key
    and timestamp match the index entry.
- **Async lookup:** `TableReader` owns `AsyncState`
  (`Idle`, `IndexPending`, `IndexReady`, `DataPending`, `DataReady`, `Done`,
  `Failed`) and drives the three phases:
  1. `prepare_index(key)` delegates to `IndexReader::prepare_lookup()`.
  2. `prepare_data()` calls `IndexReader::resolve_lookup()` after the caller
     executes the batch, then either short-circuits tombstones or delegates
     data-block preparation to `DataReader::prepare_read()`.
  3. `finish_get(out)` calls `DataReader::resolve_read()` after the second batch
     execution, then extracts inline or blob values.
     `TableReader` only stages operations; the caller calls
     `BatchReader::execute()` between phases. `abort_async()` drains any pending
     operation and resets both child readers and the state machine.
- **Iteration:** `new_iterator()` stays synchronous over the cached block paths,
  walking index blocks via `IndexReader::read_block()` and resolving entries
  through `DataReader::get()`.

`DataBlockReader` and `IndexBlockReader` operate only on already decompressed
block bodies; all file framing, decompression, cache, and batch logic lives in
`IndexReader` and `DataReader`.

---

## 8. Tombstone Handling Across Files

Because index entries are self-describing (`type`, `timestamp`, and locator
fields all live in the index block):

- Tombstones are written only as entries inside an `IndexBlock`.
- `IndexWriter` forces tombstone locator fields to zero
  (`data_block_offset = 0`, `data_block_size = 0`, `data_slot_index = 0`).
- No tombstone record is written to `-data.andb` and no tombstone record is
  written to a vLog file.
- On lookup, once an index entry with `type == Tombstone` is found, the reader
  returns the tombstone using the index entry's `timestamp` directly and skips
  data-block and vLog I/O entirely.
- Non-tombstone index entries with `type == Inline` or `type == Blob` use the
  locator fields to fetch the corresponding data block record.

---

## 9. Component Reference

| Component                                | Files                             | Responsibility                                                                            |
| ---------------------------------------- | --------------------------------- | ----------------------------------------------------------------------------------------- |
| `CompressorRegistry`                     | `src/util/compressor_registry.h`  | DB-owned add-only registry of codecs; built-ins prefilled; id lookup; compression level   |
| `DataBlockBuilder` / `DataBlockReader`   | `src/sstable/data_block.{h,cc}`   | Encode/parse uncompressed DataBlock bodies                                                |
| `DataWriter`                             | `src/sstable/data_writer.{h,cc}`  | Write data file header, block frames, compression fallback, sync/close                    |
| `IndexBlockBuilder` / `IndexBlockReader` | `src/sstable/index_block.{h,cc}`  | Encode/parse index block bodies                                                           |
| `IndexWriter`                            | `src/sstable/index_writer.{h,cc}` | Write framed index blocks, summary, filter, footer                                        |
| `SummaryBuilder` / `SummaryReader`       | `src/sstable/summary.{h,cc}`      | Map each index block's last key to offset and framed stored size                          |
| `FilterBuilder` / `FilterReader`         | `src/sstable/filter.{h,cc}`       | Build and query the table-level key filter                                                |
| `TableWriter`                            | `src/sstable/table_writer.{h,cc}` | Coordinate ordering, pending index entries, data/index finishing and abort cleanup        |
| `IndexReader`                            | `src/sstable/index_reader.{h,cc}` | Index-file reader: footer/summary/filter, cached/decompressed blocks, sync + async lookup |
| `DataReader`                             | `src/sstable/data_reader.{h,cc}`  | Data-file reader: header, cached/decompressed blocks, sync + async entry reads            |
| `TableReader`                            | `src/sstable/table_reader.{h,cc}` | Orchestrate index/data readers, async phases, blobs, and table iteration                  |
| `vLog` encode/parse                      | `src/sstable/vlog.h`              | Encode one vLog record and parse/decompress one record with registry lookup               |
| `TableCache`                             | `src/sstable/table_cache.h`       | Cache opened `TableReader` instances and pass through caches, registry, and batch reader  |
