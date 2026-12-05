add_executable(stratakv-server server_main.cc)
target_link_libraries(stratakv-server PRIVATE stratakv_server stratakv_warnings)

add_executable(stratakv-cli cli_main.cc)
target_link_libraries(stratakv-cli PRIVATE stratakv_server stratakv_warnings)

add_executable(stratakv-bench bench_main.cc)
target_link_libraries(stratakv-bench PRIVATE stratakv stratakv_warnings)

install(TARGETS stratakv-server stratakv-cli stratakv-bench RUNTIME DESTINATION bin)
