![AnchorDB](.github/assets/anchordb-logo-dark.svg)

> **Work in progress.** AnchorDB is under active development and is **not**
> ready for production use. The public API, on-disk formats, and build setup may
> change without notice.

AnchorDB is a from-scratch LSM-tree storage engine written in C++20, organized
as a WiscKey-style key-value/blob store. It follows the LevelDB/RocksDB lineage:
an in-memory skiplist memtable, a write-ahead log, SSTables on disk, block
compression, per-table filters, and a separate value log for large values.

## Status

> **In flux.** `src/sstable/` and `src/db/` are under active rework; interfaces,
> on-disk formats, and invariants may change between commits. Some `src/db/`
> files currently reference components being moved or rewritten.

The storage primitives and supporting layers:

- Arena-backed single-writer/multi-reader skiplist memtable with
  timestamp/type-ordered entries (`src/memtable/`)
- Two-file SSTable format (`-index.andb` and `-data.andb`): framed data blocks,
  framed index blocks, summary, per-table filters, and 52-byte index footer.
  Format version 1; documented in [`docs/sstable.md`](docs/sstable.md)
- Active SSTable components: `DataBlock{Builder,Reader}`,
  `DataWriter`/`DataReader`, `IndexBlock{Builder,Reader}`,
  `IndexWriter`/`IndexReader`, `Summary{Builder,Reader}`,
  `Filter{Builder,Reader}`, `TableWriter`, `TableReader`, and `TableCache`
  (`src/sstable/`)
- vLog record encoding/decoding with per-record compression
  (`src/sstable/vlog.h`), resolved by `TableReader` through `VlogReaderCache`
  (`src/sstable/vlog_cache.h`)
- `CompressorRegistry`: DB-owned, add-only codec registry used by readers to
  resolve on-disk compressor ids; compression is reported in headers, never as
  an entry type (`src/util/compressor_registry.h`)
- Generic record log shared by the write-ahead log and MANIFEST
  (`src/db/log.{h,cc}`, `wal.h`, `manifest.{h,cc}`)
- Version metadata, `VersionEdit` encoding, MANIFEST replay and version sets
  (`src/db/version*`, `manifest*`, `file_metadata.h`)
- Flush job that writes one immutable memtable to an SSTable and returns its
  `FileMetaData` (`src/db/flush.{h,cc}`)
- Cache layer: LRU, LIRS, CLOCK-Pro, and ARC replacement policies behind a
  16-shard `ShardedCache`, with Robin Hood, linear, and Swiss hash-map backends
  (`src/cache/`)
- Block cache, table cache, and vLog reader cache (`src/sstable/`:
  `block_cache.h`, `table_cache.h`, `vlog_cache.h`)
- Filters: bloom, cuckoo, and ribbon (`src/util/filter/`)
- Environment and file layers, with optional `io_uring` on Linux, `O_DIRECT`,
  and Windows IOCP (`src/env/`, `src/file/`)
- Memory helpers: arena allocator, 4096-byte-aligned buffers, and object pools
  (`src/memory/`)
- Compression codecs: zstd, snappy, lz4, and zlib (`src/util/compressor.cc`)
- DB-level read helpers under `src/db/`: `ResolvingIterator`, `PointLookup`, and
  a forward-only `MergeScan`; write helpers for WAL/MANIFEST records and flush

The layers that tie them together are still being built:

- Compaction driver (no `Compaction`/`CompactionJob` yet)
- vLog write path and garbage collection
- Snapshots (point lookup and merge scan currently target latest-only reads)
- Public `db.h` and a DB facade; nothing opens a database yet
- Recovery wiring for the full database lifecycle
- Broader tests and benchmarks

The memtable stores unresolved entries: blob entries carry an encoded
`BlobHandle` and are not read back through the memtable. `TableReader` resolves
blob entries by reading the referenced vLog record through `VlogReaderCache`.
The DB write path and full integration are not complete yet, so the API and
on-disk formats should be considered unstable.

## Requirements

- A C++20 compiler
- CMake 3.23+
- [vcpkg](https://github.com/microsoft/vcpkg) with `VCPKG_ROOT` set for the
  bundled preset. `vcpkg.json` requests `zstd`, `snappy`, `lz4`, `zlib`, and
  `gperftools`.
- [GoogleTest](https://github.com/google/googletest) when tests are enabled
- Linux/Unix: `liburing` is **optional** (found through pkg-config). Without it
  the build warns and falls back to synchronous I/O.
- Linux: `tcmalloc` (`gperftools`) is optional. Windows/macOS: `mimalloc` is
  optional. Without them the system allocator is used.

Windows builds use IOCP instead of `io_uring`/POSIX I/O.

## Build

```sh
cmake --preset default
cmake --build --preset default -j
```

The `default` preset configures a `Debug` Ninja build in `build/linux` with
`CMAKE_EXPORT_COMPILE_COMMANDS=ON` and produces the static library
`build/linux/libanchordb.a`. It reads the vcpkg toolchain from `$VCPKG_ROOT`; a
different vcpkg location requires overriding `CMAKE_TOOLCHAIN_FILE`.

A `windows` preset cross-compiles for `x64-mingw-static` using
`cmake/toolchain-windows.cmake` (tests are disabled there).

### Tests

`BUILD_TESTS` is enabled by default when not cross-compiling and requires
GoogleTest. The test executable is `anchordb_tests`:

```sh
cmake --build build/linux --target anchordb_tests
./build/linux/anchordb_tests
# or
ctest --test-dir build/linux
```

Current tests cover the cache layer, a few file helpers, and `AlignedBuffer`.
Run a subset with `--gtest_filter='LruCacheTest.*'`.

### Build options

| Option         | Default             | Effect                                                                                 |
| -------------- | ------------------- | -------------------------------------------------------------------------------------- |
| `USE_ASYNC_IO` | `ON`                | Use `io_uring` on Linux when `liburing` is found (IOCP on Windows); otherwise sync I/O |
| `USE_TCMALLOC` | `ON`                | Link tcmalloc process-wide on Linux; falls back to the system allocator                |
| `USE_MIMALLOC` | `ON`                | Link mimalloc process-wide on Windows/macOS; falls back to the system allocator        |
| `BUILD_TESTS`  | `ON` (off if cross) | Build `anchordb_tests` (requires GTest)                                                |

The compression codecs are detected individually with `find_package`. If a codec
is missing, the build still succeeds and that codec silently becomes
unavailable (compression disabled / pass-through). On x86-64 the build adds
`-msse4.2 -mavx2` (ARM64 adds `-march=armv8-a+crc+simd`); IPO/LTO is enabled
when supported.

## Layout

- `include/anchordb/` — public headers (`options.h`, `env.h`, `comparator.h`,
  `compressor.h`, `filter.h`, `iterator.h`, `cache.h`, `status.h`,
  `anchordb_namespace.h`, `export.h`)
- `src/` — implementation, grouped by subsystem:
  - `cache/` — LRU, LIRS, CLOCK-Pro, ARC, ring, and sharded cache wrapper
  - `db/` — internal formats, WAL/MANIFEST logs, flush, versioning, and
    read helpers (`ResolvingIterator`, `PointLookup`, `MergeScan`)
  - `env/` — platform environment and POSIX/Windows I/O
  - `file/` — file naming, POSIX and Windows readers/writers, batch readers,
    locking, and file utilities
  - `memory/` — arena allocator, aligned buffers, and object pools
  - `memtable/` — skiplist and memtable table
  - `port/` — platform and portability definitions
  - `sstable/` — data/index blocks, summary, filters, table writer/reader,
    caches, and vLog encoding
  - `util/` — coding, CRC32, hashing, compression and codec registry, filters,
    map/list containers, logging, and thread pool
- `tests/` — GoogleTest suite
- `docs/` — format and design documentation

## Documentation

- [docs/sstable.md](docs/sstable.md) — binary layout of the index/data files,
  index/data blocks, summary, filters, vLog entries, and component reference
- [AGENTS.md](AGENTS.md) — contributor and agent instructions

## License

Apache-2.0. See [LICENSE](LICENSE) for details.
