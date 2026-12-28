next_part(json json.cpp merge.cpp)
add_executable(next_json_tests tests.cpp)
target_link_libraries(next_json_tests PRIVATE next_json)
add_test(NAME json COMMAND next_json_tests)
