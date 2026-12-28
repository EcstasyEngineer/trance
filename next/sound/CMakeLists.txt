next_part(sound sound.cpp feed.cpp wasapi.cpp USES next_entrain ole32 avrt)

add_executable(next_sound_tests ../engine/tests/check.cpp tests.cpp)
target_link_libraries(next_sound_tests PRIVATE next_sound)
add_test(NAME sound_tests COMMAND next_sound_tests)
# Plays silence on the real device: see the file. Not one of the tests.
add_executable(next_sound_probe probe.cpp)
target_link_libraries(next_sound_probe PRIVATE next_sound)
