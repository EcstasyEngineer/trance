next_part(show schema.cpp disk.cpp kinds.cpp folder.cpp ahead.cpp settings.cpp convert.cpp USES next_json)
add_executable(next_show_tests tests.cpp)
target_link_libraries(next_show_tests PRIVATE next_show)
add_test(NAME show COMMAND next_show_tests)
