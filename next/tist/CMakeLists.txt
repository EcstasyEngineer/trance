# The program next_tist is this part, main.cpp and tist.manifest.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS guide.txt)
file(READ guide.txt guide)
configure_file(guide.cpp.in guide.cpp @ONLY)
next_part(console sight.cpp text.cpp files.cpp player.cpp commands.cpp computers.cpp check.cpp mcp.cpp convert.cpp import.cpp link.cpp window.cpp
  ${CMAKE_CURRENT_BINARY_DIR}/guide.cpp USES next_wire next_json next_show next_lang next_menu next_media next_webm ole32 shlwapi windowscodecs)

add_executable(next_stand_in stand_in_main.cpp stand_in.cpp)
target_link_libraries(next_stand_in PRIVATE next_console)
add_executable(next_tist_tests tests.cpp sight_tests.cpp player_tests.cpp stand_in.cpp)
target_link_libraries(next_tist_tests PRIVATE next_console)
add_test(NAME tist_tests COMMAND next_tist_tests)
