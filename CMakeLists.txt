cmake_minimum_required(VERSION 3.5)
project(LSMEngine VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
    add_compile_options(/W4 /O2)
else()
    add_compile_options(-Wall -Wextra -O2)
endif()

include_directories(${CMAKE_SOURCE_DIR}/include)

# Core storage engine library
set(LIB_SOURCES
    src/bloom_filter.cpp
    src/skiplist.cpp
    src/memtable.cpp
    src/wal.cpp
    src/sstable.cpp
    src/compactor.cpp
    src/lsm_engine.cpp
)

add_library(lsm_engine_lib STATIC ${LIB_SOURCES})
target_include_directories(lsm_engine_lib PUBLIC ${CMAKE_SOURCE_DIR}/include)

find_package(Threads REQUIRED)
target_link_libraries(lsm_engine_lib PUBLIC Threads::Threads)

# Query language library
set(QUERY_SOURCES
    src/query_parser.cpp
    src/query_optimizer.cpp
    src/query_executor.cpp
)

add_library(lsm_query_lib STATIC ${QUERY_SOURCES})
target_link_libraries(lsm_query_lib PUBLIC lsm_engine_lib)

# Executables
add_executable(lsm_engine src/main.cpp)
target_link_libraries(lsm_engine PRIVATE lsm_engine_lib)

add_executable(lsm_benchmark src/benchmark.cpp)
target_link_libraries(lsm_benchmark PRIVATE lsm_engine_lib)

add_executable(lsmql src/query_repl.cpp)
target_link_libraries(lsmql PRIVATE lsm_query_lib)

add_executable(lsm_server src/lsm_server.cpp)
target_link_libraries(lsm_server PRIVATE lsm_query_lib)
