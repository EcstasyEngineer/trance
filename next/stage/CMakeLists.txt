next_part(stage screen.cpp tray.cpp gl.cpp USES opengl32 gdi32 user32 shell32 dwmapi)
add_executable(next_stage_tests tests.cpp)
target_link_libraries(next_stage_tests PRIVATE next_stage)
add_test(NAME stage COMMAND next_stage_tests)
# They draw, and OpenGL 4 is not everywhere.
set_tests_properties(stage PROPERTIES LABELS gpu)
