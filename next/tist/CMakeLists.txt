# The program next_tist is this part, main.cpp and tist.manifest.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS guide.txt)
file(READ guide.txt guide)
configure_file(guide.cpp.in guide.cpp @ONLY)
next_part(console sight.cpp text.cpp files.cpp player.cpp commands.cpp computers.cpp check.cpp mcp.cpp convert.cpp import.cpp window.cpp
  ${CMAKE_CURRENT_BINARY_DIR}/guide.cpp USES next_wire next_json next_show next_lang ole32 shlwapi windowscodecs)
