# The patterns that come with trance go into the program as they are.
foreach(pattern accelerate slow_flash sub_text flash_text parallel super_parallel animation super_fast)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS patterns/${pattern}.pattern)
  file(READ patterns/${pattern}.pattern ${pattern})
endforeach()
configure_file(builtins.cpp.in builtins.cpp @ONLY)
next_part(lang lang.cpp parser.cpp ${CMAKE_CURRENT_BINARY_DIR}/builtins.cpp)
