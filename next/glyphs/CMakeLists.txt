next_part(glyphs HOT sfnt.cpp cff.cpp raster.cpp fonts.cpp)
add_executable(next_glyphs_tests tests.cpp)
target_link_libraries(next_glyphs_tests PRIVATE next_glyphs)
add_test(NAME glyphs COMMAND next_glyphs_tests)
