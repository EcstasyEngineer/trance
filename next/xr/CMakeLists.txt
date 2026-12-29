next_part(xr headset.cpp search.cpp USES next_stage next_json advapi32)
add_executable(next_xr_tests tests.cpp)
target_link_libraries(next_xr_tests PRIVATE next_xr)
add_test(NAME xr COMMAND next_xr_tests)
# They draw, and OpenGL 4 is not everywhere.
set_tests_properties(xr PROPERTIES LABELS gpu)
