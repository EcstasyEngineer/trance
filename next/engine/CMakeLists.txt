next_part(engine HOT engine.cpp cast.cpp pace.cpp scene.cpp USES next_visual)

add_executable(next_engine_tests tests/check.cpp tests/sched_tests.cpp tests/visual_tests.cpp tests/engine_tests.cpp)
target_link_libraries(next_engine_tests PRIVATE next_engine)
add_test(NAME engine_tests COMMAND next_engine_tests)
