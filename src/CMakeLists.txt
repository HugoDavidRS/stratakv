add_library(stratakv
  util/arena.cc
  util/coding.cc
  util/crc32c.cc
  util/file.cc
  util/status.cc
  memtable/memtable.cc
  wal/log_reader.cc
  wal/log_writer.cc
  table/block.cc
  table/block_builder.cc
  table/block_cache.cc
  table/bloom.cc
  table/format.cc
  table/table.cc
  table/table_builder.cc
  db/db_impl.cc
  db/db_iter.cc
  db/merging_iterator.cc
  db/table_cache.cc
  db/version.cc
  db/write_batch.cc
)
add_library(stratakv::stratakv ALIAS stratakv)

target_include_directories(stratakv
  PUBLIC  ${PROJECT_SOURCE_DIR}/include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(stratakv PUBLIC Threads::Threads PRIVATE stratakv_warnings)
target_compile_features(stratakv PUBLIC cxx_std_20)

# Servidor RESP: protocolo, sockets y comandos.
add_library(stratakv_server
  server/commands.cc
  server/resp.cc
  server/server.cc
  server/socket.cc
)
target_include_directories(stratakv_server PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(stratakv_server PUBLIC STRATAKV_VERSION="${PROJECT_VERSION}")
target_link_libraries(stratakv_server PUBLIC stratakv PRIVATE stratakv_warnings)
if(WIN32)
  target_link_libraries(stratakv_server PUBLIC ws2_32)
endif()
