# Only trance-render uses this. The player has none of it.
next_part(film HOT film.cpp plan.cpp mp4.cpp nv12.cpp USES next_engine next_entrain ole32 mfplat mfreadwrite mfuuid opengl32)
# In place of a show's folder, the bank and the renderer, for tests.
next_part(studio studio.cpp USES next_film next_show next_themes next_renderer)
next_part(film_standin standin.cpp USES next_film gdi32 user32)

add_executable(next_film_tests ../engine/tests/check.cpp tests.cpp)
target_link_libraries(next_film_tests PRIVATE next_film_standin)
# Needs OpenGL, in a window that is never shown, and Windows' encoders, which every edition but N has.
add_test(NAME film_tests COMMAND next_film_tests)
set_tests_properties(film_tests PROPERTIES LABELS gpu)
