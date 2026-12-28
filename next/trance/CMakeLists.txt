# The player but for main.cpp, which gives it the real parts. The program has the name `next_trance`, so this part is called `player`.
next_part(player beat.cpp desk.cpp develop.cpp keeper.cpp player.cpp windows.cpp USES next_show next_json next_lang avrt user32)
add_executable(next_trance_tests tests.cpp)
target_link_libraries(next_trance_tests PRIVATE next_player)
add_test(NAME trance COMMAND next_trance_tests)
