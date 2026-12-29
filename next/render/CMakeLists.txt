# Not `next_render`, which is the program that makes films.
next_part(renderer HOT render.cpp pictures.cpp place.cpp png.cpp USES next_stage next_glyphs)
add_executable(next_render_tests tests.cpp)
target_link_libraries(next_render_tests PRIVATE next_renderer next_visual ole32 windowscodecs)
add_test(NAME render COMMAND next_render_tests)
# They draw, and OpenGL 4 is not everywhere.
set_tests_properties(render PROPERTIES LABELS gpu)
