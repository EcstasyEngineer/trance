next_part(wire lock.cpp chacha.cpp USES bcrypt)

add_executable(next_wire_tests tests.cpp lock_tests.cpp)
target_link_libraries(next_wire_tests PRIVATE next_wire)
add_test(NAME wire_tests COMMAND next_wire_tests)
