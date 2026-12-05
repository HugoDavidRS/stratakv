add_executable(stratakv-bench bench_main.cc)
target_link_libraries(stratakv-bench PRIVATE stratakv stratakv_warnings)

install(TARGETS stratakv-bench RUNTIME DESTINATION bin)
