next_part(engine HOT engine.cpp cast.cpp pace.cpp scene.cpp USES next_visual)

add_executable(next_engine_tests tests/check.cpp tests/sched_tests.cpp tests/visual_tests.cpp tests/engine_tests.cpp)
target_link_libraries(next_engine_tests PRIVATE next_engine)
# They go through hundreds of thousands of states.
target_compile_options(next_engine_tests PRIVATE $<$<CONFIG:Release>:/O2>)
add_test(NAME engine_tests COMMAND next_engine_tests)
# Not a test: prints how long the parts of this package take.
add_executable(next_engine_bench bench.cpp)
target_link_libraries(next_engine_bench PRIVATE next_engine next_entrain)
target_compile_options(next_engine_bench PRIVATE $<$<CONFIG:Release>:/O2>)
