# AGENTS.md

`anchordb` is a from-scratch C++20 LSM-tree storage engine (LevelDB/RocksDB lineage), organized as a WiscKey-style KV/blob store. Pre-alpha; no benchmarks, lint, or typecheck commands.

## Status

> [!WARNING]
> **`src/sstable/` and `src/db/` are work in progress and not ready to be read or relied on.** Their interfaces, on-disk formats, and invariants are still in flux. Notes here about them are best-effort and may lag the code.

- **Active SSTable components:** `IndexBlock{Builder,Reader}`, `Index{Writer,Reader}`, `DataBlock{Builder,Reader}`, `Data{Writer,Reader}`, `Summary{Builder,Reader}`, and `Filter{Builder,Reader}`. The rest of `src/sstable/` is stale until stated otherwise.
- **Stale `src/db/` code:** all uncommitted code under `src/db/` is considered stale for now.
- **No public `db.h` and no DB facade.** `include/anchordb/` holds only primitive interfaces; nothing opens a database or drives compaction.
- **Implemented in `src/db/`:** `db_format.h`, `flush`, `BlobResolver`, `ResolvingIterator`, `EntryIterator`, WAL (`wal.h`, `log.cc/.h`), `manifest`, and versioning (`version`, `version_edit`, `version_set`, `file_metadata`).
- **Present but unfinished:** `MergeScan` (forward-only merge over memtables + SSTables) and `CompactionScan` (forward-only compaction input scan; `ResolveAndRewrite` unimplemented).
- **Missing:** compaction driver (`Compaction`/`CompactionJob`), vLog GC, snapshots, vLog/DB write path.
- **Tests:** GoogleTest via the `anchordb_tests` target. Coverage is the cache layer, a few file helpers, and `AlignedBuffer`; nothing under `src/db/`, `src/sstable/`, `src/memtable/`, or `src/env/` is tested.
- **Testing convention:** one fixture per class (`struct FooTest : testing::Test` + `TEST_F`); polymorphic/base classes use a template fixture with `TYPED_TEST_SUITE`/`TYPED_TEST` (see `tests/cache/sharded_cache_test.cc`).
- **New files:** add sources to `target_sources(anchordb PRIVATE ...)` and tests to `add_executable(anchordb_tests ...)` in `CMakeLists.txt`, or they are silently never compiled.
- **Working tree:** much is uncommitted (`M`/`??` under `src/sstable/`, `src/db/`, `include/anchordb/options.h`). Check `git --no-optional-locks status` before assuming a file matches `HEAD`.
- `readorder`, `.rules`, `.zed/`, and `ARCHITECTURE.md` are gitignored local notes; they may be absent or stale.

## Code discovery

Look up in this order, falling through only when the previous step has nothing:

1. **codebase-memory-mcp graph** (project `home-tassok-anchordb`): `search_graph` → `get_code_snippet`; `trace_path` for callers/callees; `query_graph` (Cypher) for multi-hop; `get_architecture`/`get_file_outline`; `detect_changes` for diff impact.
2. **grep** for literals, error messages, config, CMake, Markdown, and excluded paths.
3. **find_path / list_directory** for filenames and layout.
4. **read_file** once the path is known.

Graph results are a best-effort index, not proof of absence. Known gaps:

- `src/env/` is **excluded by design** (`Env`, `PosixEnv`, io_uring) — always grep there.
- `include/anchordb/{cache,comparator,compressor,env,filter}.h` are **partial-parse**; use grep/read.
- `.git`, `.cache`, `.zed`, and `build/` are excluded.

When graph and source disagree, trust the source and say which was stale.

## Build & test

```bash
cmake --preset default                      # Ninja, Debug, build/linux
cmake --build --preset default -j           # build/linux/libanchordb.a
cmake --build build/linux --target anchordb_tests
./build/linux/anchordb_tests                # or: ctest --test-dir build/linux
```

- The Linux preset uses `$env{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake`; `vcpkg.json` pulls `zstd`, `snappy`, `lz4`, `zlib`, `gperftools`.
- `USE_ASYNC_IO` defaults ON: `liburing` sets `HAS_IO_URING=1`, otherwise the build warns and falls back to sync I/O.
- `.clangd` reads the compilation database from `build/`; configure first. x86_64 adds `-msse4.2 -mavx2`; IPO/LTO is enabled when supported.
- Filter: `--gtest_filter='LruCacheTest.*'` or `ctest -R ShardedCache`.
- Sanitizers: separate build with `-DCMAKE_CXX_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer' -DUSE_TCMALLOC=OFF`.

## Style

- Run `clang-format -i <file>`. Config: LLVM base, 4-space indent, 120 columns, `IndentPPDirectives: BeforeHash`, short blocks/functions allowed inline.
- Headers use `#pragma once`.
- New sources need the `// Copyright 2026 Tassok Imam Wasi` + Apache-2.0 header block.

## Architecture

- **Key encoding:** `| varint32(key_len) | user_key | timestamp (8B) | type (1B) |`. No `(seq << 8) | type` trailer; the varint prefix exists only in memtable keys (`Skiplist::seek()` compares through the same comparator). See `src/memtable/entry.h`, `src/db/db_format.h`.
- **Memtable ordering** (`KeyComparator` in `src/memtable/table.h`): user_key ascending, timestamp **descending**, `EntryType` **descending**. Seeks use `UINT64_MAX` + `EntryType::Blob`.
- **Memtable storage:** one arena-backed single-writer/multi-reader skiplist (`src/memtable/skiplist.h`); caller serializes writers. Only `Arena` exists (`src/util/arena.h`).
- **Extension points:** `Comparator`, `Compressor`, `Filter` are plain function-pointer structs. `Env`/`Logger`/readers/writers are virtual classes (`EnvWrapper` is the decorator base).
- **I/O:** `src/env/posix.cc` (io_uring + pread/pwrite) on Unix; `src/env/win.cc` + `src/file/win/*` (IOCP) on Windows. O_DIRECT is available via `Options::use_direct_io` (default `false`) and `AlignedBuffer` (4096 alignment).
- **Cache layer:** raw policies `LRU`/`ARC`/`LIRS`/`ClockPro` (`src/cache/*.h/.cc`) are per-shard classes returning their own `*Handle`. `ShardedCache<Shard, Entry>` is the only `Cache` implementation: 16 shards keyed by the top 4 bits of `xx_hash64`, each sized `ceil(capacity / 16)`. Factories `new_{lru,lirs,clock_pro,arc}_cache`; `new_cache(CacheType, ...)` dispatches.
- **Cache consumers** (`TableCache`, `VLogReaderCache`, `BlockCache`) borrow a `Cache*`, key with `CacheKeyNamespace`, and free values via `delete_entry`. Lookup-or-open uses `cache_lookup_or_open<V>()`. Ownership is `Cache::Handle` (RAII) on every path; `BlockCache::get` returns a pin.
- **Do not break:** ARC enforces capacity in charge units (post-insert demotion loop until `usage_ <= capacity_`); `LIRSCache::prune()` discards any unpinned entry (`refs == 1`) from the stack and HIR queue. Covered by `tests/cache/{arc,lirs}_test.cc`.
- **Defaults** (`include/anchordb/options.h`): `block_size` 4 KB, `data_block_size` 32 KB, `write_buffer_size` 4 MB, `max_file_size` 2 MB, `table_cache_size`/`vlog_reader_cache_size`/`block_cache_size` 8 MB, `max_open_files` 1000, `num_levels` 7. No cache constructor is wired yet.

## Gotchas

- `HAS_ZSTD`/`HAS_SNAPPY`/`HAS_LZ4`/`HAS_ZLIB` default to 0 when not found; codecs silently pass through instead of failing the build.
- tcmalloc (`USE_TCMALLOC`, default ON) links `PUBLIC`; missing tcmalloc only warns.
- `build/`, `.cache/`, and `compile_commands.json` are generated — never edit.
- SSTable read path: `filter → summary → index block → BlockCache`; `-Data.adb` blocks are framed, CRC-checked, and cached decompressed.
- `EntryType::Compressed` is vLog-only; it must never reach a memtable, `-Data.adb` record, or SSTable index slot (`TableBuilder::add` rejects it).
- `TableReader` does not read blobs: it returns the `BlobHandle` (`file_id` 4B, `size` 4B, `offset` 8B), and `BlobResolver` does all vLog I/O through `VLogReaderCache`.
