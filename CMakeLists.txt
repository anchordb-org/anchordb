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

option(USE_ASYNC_IO
    "Use async I/O if available. fall back to platform specific sync I/O"
    ON)

option(USE_TCMALLOC
    "Link tcmalloc process-wide on Linux so global new/delete route through it"
    ON)

option(USE_MIMALLOC
    "Link mimalloc process-wide on Windows and macOS so global new/delete route through it"
    ON)

if(CMAKE_CROSSCOMPILING)
    set(_default_build_tests OFF)
else()
    set(_default_build_tests ON)
endif()

option(BUILD_TESTS "Build unit tests (requires GTest)" ${_default_build_tests})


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
        src/file/util.h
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
        src/port/thread.h
        src/port/stdcxx.h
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
        src/util/iter.h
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

if(WIN32)
    target_sources(anchordb
        PRIVATE
            src/env/win.cc
            src/env/win.h
            src/file/win/batch_reader.cc
            src/file/win/batch_reader.h
            src/file/win/io.h
            src/file/win/lock_table.h
            src/file/win/rand_file.cc
            src/file/win/rand_file.h
            src/file/win/seq_file.cc
            src/file/win/seq_file.h
            src/file/win/writable_file.cc
            src/file/win/writable_file.h
            src/port/win.h
            src/util/win_logger.h
    )

    if(USE_ASYNC_IO)
        target_link_libraries(anchordb PRIVATE kernel32)
        target_compile_definitions(anchordb PRIVATE HAS_IOCP=1)
    else()
        message(STATUS "USE_ASYNC_IO=OFF: building with sync I/O.")
    endif()

elseif(UNIX)
    target_sources(anchordb
        PRIVATE
            src/env/posix.cc
            src/env/posix.h
            src/file/posix/rand_file.cc
            src/file/posix/rand_file.h
            src/file/posix/batch_reader.cc
            src/file/posix/batch_reader.h
            src/file/posix/seq_file.cc
            src/file/posix/seq_file.h
            src/file/posix/io.h
            src/file/posix/writable_file.cc
            src/file/posix/writable_file.h
            src/file/posix/lock_table.h
            src/port/posix.h
            src/util/posix_logger.h
    )

    target_compile_definitions(anchordb PRIVATE HAS_IO_URING=0)

    if(USE_ASYNC_IO)
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            find_package(PkgConfig QUIET)
            if(PkgConfig_FOUND)
                pkg_check_modules(LIBURING liburing)
            endif()

            if(LIBURING_FOUND)
                target_include_directories(anchordb PRIVATE ${LIBURING_INCLUDE_DIRS})
                target_link_libraries(anchordb PRIVATE ${LIBURING_LIBRARIES})
                target_compile_definitions(anchordb PRIVATE HAS_IO_URING=1)
            else()
                message(WARNING
                    "liburing not found; Building Linux without io_uring support.")
            endif()
        else()
            message(STATUS
                "Async I/O on ${CMAKE_SYSTEM_NAME}: no backend configured, falling back to sync I/O.")
        endif()
    else()
        message(STATUS "USE_ASYNC_IO=OFF: building with sync I/O.")
    endif()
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
    message(STATUS "Zstd found; Enabling Zstd block compression.")
else()
    message(STATUS "Zstd not found; Disabling Zstd support.")
endif()


find_package(Snappy CONFIG)
if(Snappy_FOUND)
    target_link_libraries(anchordb PRIVATE Snappy::snappy)
    target_compile_definitions(anchordb PRIVATE HAS_SNAPPY=1)
    message(STATUS "Snappy found; Enabling Snappy block compression.")
else()
    message(STATUS "Snappy not found; Disabling Snappy support.")
endif()

find_package(lz4 CONFIG)
if(lz4_FOUND)
    target_link_libraries(anchordb PRIVATE lz4::lz4)
    target_compile_definitions(anchordb PRIVATE HAS_LZ4=1)
    message(STATUS "lz4 found; Enabling lz4 block compression.")
else()
    message(STATUS "lz4 not found; Disabling lz4 support.")
endif()

find_package(ZLIB)
if(ZLIB_FOUND)
    target_link_libraries(anchordb PRIVATE ZLIB::ZLIB)
    target_compile_definitions(anchordb PRIVATE HAS_ZLIB=1)
    message(STATUS "ZLIB found; Enabling ZLIB block compression.")
else()
    message(STATUS "ZLIB not found; Disabling ZLIB support.")
endif()

# Process-wide allocator: tcmalloc on Linux, mimalloc on Windows and macOS
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    if(USE_TCMALLOC)
        find_package(PkgConfig QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(TCMALLOC IMPORTED_TARGET libtcmalloc)
            if(NOT TCMALLOC_FOUND)
                pkg_check_modules(TCMALLOC IMPORTED_TARGET libtcmalloc_minimal)
            endif()
        endif()

        if(TCMALLOC_FOUND)
            target_link_libraries(anchordb PUBLIC PkgConfig::TCMALLOC)
            target_compile_definitions(anchordb PUBLIC HAS_TCMALLOC=1)
            message(STATUS "tcmalloc found; Linking it globally as the allocator on Linux.")
        else()
            message(WARNING
                "tcmalloc not found; Falling back to the system allocator on Linux.")
        endif()
    else()
        message(STATUS "USE_TCMALLOC=OFF: using the system allocator on Linux.")
    endif()
elseif(WIN32 OR APPLE)
    if(USE_MIMALLOC)
        find_package(mimalloc CONFIG QUIET)
        if(mimalloc_FOUND)
            if(TARGET mimalloc-static)
                target_link_libraries(anchordb PUBLIC mimalloc-static)
            elseif(TARGET mimalloc)
                target_link_libraries(anchordb PUBLIC mimalloc)
            endif()
            target_compile_definitions(anchordb PUBLIC HAS_MIMALLOC=1)
            message(STATUS "mimalloc found; Linking it globally as the allocator on ${CMAKE_SYSTEM_NAME}.")
        else()
            find_package(PkgConfig QUIET)
            if(PkgConfig_FOUND)
                pkg_check_modules(MIMALLOC IMPORTED_TARGET mimalloc)
            endif()

            if(MIMALLOC_FOUND)
                target_link_libraries(anchordb PUBLIC PkgConfig::MIMALLOC)
                target_compile_definitions(anchordb PUBLIC HAS_MIMALLOC=1)
                message(STATUS "mimalloc found via PkgConfig; Linking it globally on ${CMAKE_SYSTEM_NAME}.")
            else()
                message(WARNING
                    "mimalloc not found; Falling back to the system allocator on ${CMAKE_SYSTEM_NAME}.")
            endif()
        endif()
    else()
        message(STATUS "USE_MIMALLOC=OFF: using the system allocator on ${CMAKE_SYSTEM_NAME}.")
    endif()
endif()

if(BUILD_TESTS)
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
        tests/util/aligned_buffer_test.cc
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
else()
    message(STATUS "ANCHORDB_BUILD_TESTS=OFF: skipping test targets and GTest.")
endif()
