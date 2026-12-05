cmake_minimum_required(VERSION 3.23)

project(anchordb VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(CMAKE_EXPORT_COMPILE_COMMANDS)
    execute_process(
        COMMAND ${CMAKE_COMMAND} -E create_symlink
            "${CMAKE_BINARY_DIR}/compile_commands.json"
            "${CMAKE_SOURCE_DIR}/compile_commands.json"
    )
endif()

option(ANCHORDB_USE_IO_URING
    "Use io_uring for asynchronous I/O on Linux when liburing is available"
    ON)
option(ANCHORDB_DIRECT_IO_DEFAULT
    "Open files with O_DIRECT by default in the POSIX environment"
    ON)
option(ANCHORDB_USE_TCMALLOC
    "Link tcmalloc process-wide so global new/delete route through it"
    ON)


add_library(anchordb STATIC)

target_compile_definitions(anchordb PUBLIC ANCHORDB_STATIC_DEFINE)

target_sources(anchordb
    PUBLIC
        FILE_SET HEADERS
        BASE_DIRS
            include
        FILES
            include/anchordb/anchordb_namespace.h
            include/anchordb/cache.h
            include/anchordb/comparator.h
            include/anchordb/compressor.h
            include/anchordb/env.h
            include/anchordb/export.h
            include/anchordb/filter.h
            include/anchordb/iterator.h
            include/anchordb/options.h
            include/anchordb/status.h
)

target_sources(anchordb
    PRIVATE
        src/cache/cache.cc
        src/cache/cache_key.h
        src/cache/cache_wrapper.h
        src/cache/key_index.h
        src/cache/sharded_cache.h
        src/cache/util.h
        src/cache/arc.h
        src/cache/arc.cc
        src/cache/clockpro.h
        src/cache/clockpro.cc
        src/cache/lirs.h
        src/cache/lirs.cc
        src/cache/lru.h
        src/cache/lru.cc
        src/cache/detail/ring.h
        src/cache/detail/ring.cc
        src/cache/detail/swiss_map.h
        src/cache/detail/robinhood_map.h
        src/cache/detail/linear_map.h
        src/cache/detail/list.h
        src/db/db_format.h
        src/db/file_metadata.h
        src/db/flush.h
        src/db/flush.cc
        src/db/iterator.cc
        src/db/log.h
        src/db/log.cc
        src/db/manifest.h
        src/db/manifest.cc
        src/db/version.h
        src/db/version.cc
        src/db/version_edit.h
        src/db/version_edit.cc
        src/db/version_set.h
        src/db/version_set.cc
        src/db/wal.h
        src/db/vlog_reader_cache.h
        src/db/vlog_reader_cache.cc
        src/db/blob_resolver.h
        src/db/blob_resolver.cc
        src/db/entry_iterator.h
        src/db/entry_iterator.cc
        src/db/resolving_iterator.h
        src/db/resolving_iterator.cc
        src/db/pending_read.h
        src/db/batch_driver.h
        src/db/batch_driver.cc
        src/db/point_lookup_op.h
        src/db/point_lookup_op.cc
        src/db/memtable_lookup_op.h
        src/db/memtable_lookup_op.cc
        src/db/blob_resolve_op.h
        src/db/blob_resolve_op.cc
        src/db/point_lookup.h
        src/db/point_lookup.cc
        src/db/iterator_seek_op.h
        src/db/iterator_seek_op.cc
        src/db/iterator_prefetch_op.h
        src/db/iterator_prefetch_op.cc
        src/db/merge_scan.h
        src/db/merge_scan.cc
        src/db/compaction_scan.h
        src/db/compaction_scan.cc
        src/env/env.cc
        src/env/env_default.h
        src/file/file_meta.h
        src/file/filename.h
        src/file/filename.cc
        src/file/limiter.h
        src/file/lock_table.h
        src/memtable/entry.h
        src/memtable/entry.cc
        src/memtable/skiplist.h
        src/memtable/table.h
        src/memtable/table.cc
        src/port/port.h
        src/port/port_thread.h
        src/port/port_stdcxx.h
        src/sstable/data_block.h
        src/sstable/data_block.cc
        src/sstable/block_cache.h
        src/sstable/block_cache.cc
        src/sstable/data_record.h
        src/sstable/data_record.cc
        src/sstable/filter.h
        src/sstable/filter.cc
        src/sstable/index_block.h
        src/sstable/index_block.cc
        src/sstable/summary.h
        src/sstable/summary.cc
        src/sstable/table_file_set.h
        src/sstable/table_builder.h
        src/sstable/table_builder.cc
        src/sstable/table_reader.h
        src/sstable/table_reader.cc
        src/sstable/table_cache.h
        src/sstable/table_cache.cc
        src/sstable/table_cursor.h
        src/sstable/table_cursor.cc
        src/util/aligned_buffer.h
        src/util/arena.h
        src/util/arena.cc
        src/util/coding.h
        src/util/coding.cc
        src/util/comparator.cc
        src/util/compressor.cc
        src/util/crc32.h
        src/util/crc32.cc
        src/util/hash.h
        src/util/hash.cc
        src/util/random.h
        src/util/status.cc
        src/util/thread_pool.h
        src/util/filter/bloom.h
        src/util/filter/bloom.cc
        src/util/filter/cuckoo.h
        src/util/filter/cuckoo.cc
        src/util/filter/ribbon.h
        src/util/filter/ribbon.cc
        src/util/filter/filter.cc
)

# Currently these implementations are stale and commented out.
# they don't align with current changes.
# windows specific port will come sooner once the core public API stables
# and internals get a stable architecture.
# till then these can be moved or removed without any concern
if(WIN32)
    target_sources(anchordb
        PRIVATE
            src/env/win.cc
            src/env/win.h
            src/file/win/random_access_reader.cc
            src/file/win/random_access_reader.h
            src/file/win/read_batcher.cc
            src/file/win/read_batcher.h
            src/file/win/sequential_reader.cc
            src/file/win/sequential_reader.h
            src/file/win/writer.cc
            src/file/win/writer.h
            src/port/port_win.h
            src/util/win_logger.h
    )

    # Locate and link IOCP for the Windows I/O completion port engine layer
    # IOCP is part of the Windows SDK, no separate package needed.
    # Kernel32.lib provides the IOCP functions (CreateIoCompletionPort, etc.)
    target_link_libraries(anchordb PRIVATE kernel32)
elseif(UNIX AND NOT APPLE)
    target_sources(anchordb
        PRIVATE
            src/env/posix.cc
            src/env/posix.h
            src/file/posix/random_access_reader.cc
            src/file/posix/random_access_reader.h
            src/file/posix/read_batcher.cc
            src/file/posix/read_batcher.h
            src/file/posix/sequential_reader.cc
            src/file/posix/sequential_reader.h
            src/file/posix/sync_io.h
            src/file/posix/writer.cc
            src/file/posix/writer.h
            src/file/posix/lock_table.h
            src/port/port_posix.h
            src/util/posix_logger.h
    )

    # Locate and link liburing for the io_uring engine layer. io_uring is
    # optional: without liburing the environment still builds and runs using
    # the synchronous fallback paths.
    if(ANCHORDB_USE_IO_URING)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(LIBURING liburing)
        if (LIBURING_FOUND)
            target_include_directories(anchordb PRIVATE ${LIBURING_INCLUDE_DIRS})
            target_link_libraries(anchordb PRIVATE ${LIBURING_LIBRARIES})
            target_compile_definitions(anchordb PRIVATE HAS_IO_URING=1)
        else()
            message(WARNING
                "liburing not found; building without io_uring support "
                "(synchronous I/O only)")
            target_compile_definitions(anchordb PRIVATE HAS_IO_URING=0)
        endif()
    else()
        message(STATUS "ANCHORDB_USE_IO_URING=OFF: synchronous I/O only")
        target_compile_definitions(anchordb PRIVATE HAS_IO_URING=0)
    endif()

    target_compile_definitions(anchordb
        PRIVATE ANCHORDB_DIRECT_IO_DEFAULT=$<BOOL:${ANCHORDB_DIRECT_IO_DEFAULT}>)
endif()

target_include_directories(anchordb
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

# Compiler flags for hardware acceleration
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|i[3-6]86")
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
        target_compile_options(anchordb PRIVATE -msse4.2 -mavx2)
    elseif(MSVC)
        target_compile_options(anchordb PRIVATE /arch:AVX2)
    endif()
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64|ARM64")
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
        target_compile_options(anchordb PRIVATE -march=armv8-a+crc+simd)
    endif()
endif()

# IPO (Interprocedural Optimization)
include(CheckIPOSupported)
check_ipo_supported(RESULT ipo_supported OUTPUT ipo_error)
if(ipo_supported)
    # Enables Link-Time Optimization for maximum cross-translation-unit inlining
    set_target_properties(anchordb PROPERTIES INTERPROCEDURAL_OPTIMIZATION TRUE)
endif()

if(UNIX)
    include(CheckCXXSymbolExists)
    check_cxx_symbol_exists(fdatasync "unistd.h" HAS_FDATASYNC)
    check_cxx_symbol_exists(F_FULLFSYNC "fcntl.h" HAS_FULLFSYNC)
    check_cxx_symbol_exists(O_CLOEXEC "fcntl.h" HAS_O_CLOEXEC)
endif()

if(HAS_FDATASYNC)
    target_compile_definitions(anchordb PRIVATE HAS_FDATASYNC=1)
elseif(HAS_FULLFSYNC)
    target_compile_definitions(anchordb PRIVATE HAS_FULLFSYNC=1)
endif()

if(HAS_O_CLOEXEC)
    target_compile_definitions(anchordb PRIVATE HAS_O_CLOEXEC=1)
endif()

find_package(zstd CONFIG)
if(zstd_FOUND)
    target_link_libraries(anchordb PRIVATE zstd::libzstd)
    target_compile_definitions(anchordb PRIVATE HAS_ZSTD=1)
    message(STATUS "Zstd found! Enabling Zstd block compression.")
else()
    message(STATUS "Zstd NOT found. Disabling Zstd support.")
endif()


find_package(Snappy CONFIG)
if(Snappy_FOUND)
    target_link_libraries(anchordb PRIVATE Snappy::snappy)
    target_compile_definitions(anchordb PRIVATE HAS_SNAPPY=1)
    message(STATUS "Snappy found! Enabling Snappy block compression.")
else()
    message(STATUS "Snappy NOT found. Disabling Snappy support.")
endif()

find_package(lz4 CONFIG)
if(lz4_FOUND)
    target_link_libraries(anchordb PRIVATE lz4::lz4)
    target_compile_definitions(anchordb PRIVATE HAS_LZ4=1)
    message(STATUS "lz4 found! Enabling lz4 block compression.")
else()
    message(STATUS "lz4 NOT found. Disabling lz4 support.")
endif()

find_package(ZLIB)
if(ZLIB_FOUND)
    target_link_libraries(anchordb PRIVATE ZLIB::ZLIB)
    target_compile_definitions(anchordb PRIVATE HAS_ZLIB=1)
    message(STATUS "ZLIB found! Enabling ZLIB block compression.")
else()
    message(STATUS "ZLIB NOT found. Disabling ZLIB support.")
endif()

# tcmalloc (process-wide allocator)
if(ANCHORDB_USE_TCMALLOC)
    find_package(PkgConfig REQUIRED)
    if(WIN32)
        # gperftools on Windows/MinGW provides libtcmalloc_minimal
        pkg_check_modules(TCMALLOC IMPORTED_TARGET libtcmalloc_minimal)
    else()
        pkg_check_modules(TCMALLOC IMPORTED_TARGET libtcmalloc)
        if(NOT TCMALLOC_FOUND)
            pkg_check_modules(TCMALLOC IMPORTED_TARGET libtcmalloc_minimal)
        endif()
    endif()

    if(TCMALLOC_FOUND)
        target_link_libraries(anchordb PUBLIC PkgConfig::TCMALLOC)
        target_compile_definitions(anchordb PUBLIC ANCHORDB_HAS_TCMALLOC=1)
        message(STATUS "tcmalloc found! Linking it globally as the allocator.")
    else()
        message(WARNING
            "tcmalloc not found; falling back to the system allocator.")
    endif()
else()
    message(STATUS "ANCHORDB_USE_TCMALLOC=OFF: using the system allocator")
endif()


enable_testing()

find_package(GTest CONFIG REQUIRED)

add_executable(anchordb_tests
    tests/test_main.cc
    tests/cache/detail/linear_map_test.cc
    tests/cache/detail/list_test.cc
    tests/cache/detail/ring_test.cc
    tests/cache/detail/robinhood_map_test.cc
    tests/cache/detail/swiss_map_test.cc
    tests/cache/arc_test.cc
    tests/cache/lirs_test.cc
    tests/cache/clockpro_test.cc
    tests/cache/lru_test.cc
    tests/cache/sharded_cache_test.cc
    tests/file/filename_test.cc
    tests/file/limiter_test.cc
    tests/file/lock_table_test.cc
)

target_link_libraries(anchordb_tests
    PRIVATE
        anchordb
        GTest::gtest_main
)

target_include_directories(anchordb_tests
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/tests
)

include(GoogleTest)
if(CMAKE_CROSSCOMPILING)
    gtest_discover_tests(anchordb_tests DISCOVERY_MODE PRE_TEST)
else()
    gtest_discover_tests(anchordb_tests)
endif()

