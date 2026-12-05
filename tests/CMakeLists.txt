find_package(GTest 1.14 QUIET)
if(NOT GTest_FOUND)
  include(FetchContent)
  FetchContent_Declare(googletest
    URL https://github.com/google/googletest/releases/download/v1.17.0/googletest-1.17.0.tar.gz
    URL_HASH SHA256=65fab701d9829d38cb77c14acdc431d2108bfdbf8979e40eb8ae567edf10b27c
    DOWNLOAD_EXTRACT_TIMESTAMP ON)
  set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(googletest)
endif()

add_executable(stratakv_tests
  status_test.cc
  coding_test.cc
  crc32c_test.cc
  skiplist_test.cc
  memtable_test.cc
  write_batch_test.cc
  wal_test.cc
  bloom_test.cc
  block_test.cc
  table_test.cc
  block_cache_test.cc
  merging_iterator_test.cc
  manifest_test.cc
  db_test.cc
  recovery_test.cc
  compaction_test.cc
  concurrency_test.cc
  model_test.cc
  resp_test.cc
  commands_test.cc
  server_test.cc
)
target_include_directories(stratakv_tests PRIVATE ${PROJECT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(stratakv_tests PRIVATE stratakv stratakv_server GTest::gtest_main stratakv_warnings)

include(GoogleTest)
gtest_discover_tests(stratakv_tests DISCOVERY_TIMEOUT 60)
