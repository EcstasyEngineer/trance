next_part(wire lock.cpp chacha.cpp end.cpp pipe.cpp net.cpp own.cpp server.cpp client.cpp USES next_json bcrypt ws2_32 advapi32)

add_executable(next_wire_tests tests.cpp lock_tests.cpp end_tests.cpp pipe_tests.cpp net_tests.cpp)
target_link_libraries(next_wire_tests PRIVATE next_wire)
add_test(NAME wire_tests COMMAND next_wire_tests)

add_executable(next_wire_bench EXCLUDE_FROM_ALL bench.cpp)
target_link_libraries(next_wire_bench PRIVATE next_wire)
