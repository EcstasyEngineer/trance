# The new C++ version of trance. Configure with the preset `windows-next`, build with `next-release` or `next-debug`.
# One folder is one part, as in blood/. Nothing here uses src/.
if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "next/ is for 64-bit Windows, built with MSVC")
endif()
find_package(unofficial-libvpx CONFIG REQUIRED)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
# CMake's own Release flags are /O2 /Ob2 /DNDEBUG. Parts are small unless they say HOT.
set(CMAKE_CXX_FLAGS_RELEASE "/DNDEBUG")

add_library(next_options INTERFACE)
target_include_directories(next_options INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(next_options INTERFACE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _HAS_EXCEPTIONS=1 _CRT_SECURE_NO_WARNINGS)
target_compile_options(next_options INTERFACE /W4 /WX /MP /permissive- /utf-8 /Zc:__cplusplus /Zc:inline /fp:precise
  $<$<CONFIG:Release>:/GL /Gy /Gw /GF /GR->)
target_link_options(next_options INTERFACE
  $<$<CONFIG:Release>:/LTCG /OPT:REF /OPT:ICF /INCREMENTAL:NO /MAP /MAPINFO:EXPORTS>)

# next_part(NAME [HOT] SOURCES.. [USES other parts and Windows libraries..])
# HOT is for what runs for every frame, pixel or sample.
function(next_part name)
  cmake_parse_arguments(P "HOT" "" "USES" ${ARGN})
  add_library(next_${name} STATIC ${P_UNPARSED_ARGUMENTS})
  target_link_libraries(next_${name} PUBLIC next_options ${P_USES})
  target_compile_options(next_${name} PRIVATE $<$<CONFIG:Release>:$<IF:$<BOOL:${P_HOT}>,/O2,/O1>>)
endfunction()

next_part(sched HOT sched/sched.cpp)

set(patterns accelerate slow_flash sub_text flash_text parallel super_parallel animation super_fast)
foreach(pattern ${patterns})
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS lang/patterns/${pattern}.pattern)
  file(READ lang/patterns/${pattern}.pattern ${pattern})
endforeach()
configure_file(lang/builtins.cpp.in builtins.cpp @ONLY)
next_part(lang lang/lang.cpp lang/parser.cpp ${CMAKE_CURRENT_BINARY_DIR}/builtins.cpp)

next_part(show show/schema.cpp)

next_part(visual HOT visual/visual.cpp USES next_sched next_lang)

# The hello versions: they show what the runtime, OpenGL, WASAPI and libvpx cost. The real programs take their place.
add_executable(next_trance WIN32 trance/hello.cpp)
target_link_libraries(next_trance PRIVATE next_options unofficial::libvpx::libvpx opengl32 gdi32 user32 ole32 avrt)
add_executable(next_tist tist/main.cpp)
target_link_libraries(next_tist PRIVATE next_options)
add_executable(next_render film/main.cpp)
target_link_libraries(next_render PRIVATE next_options)
set_target_properties(next_trance PROPERTIES OUTPUT_NAME trance)
set_target_properties(next_tist PROPERTIES OUTPUT_NAME tist)
set_target_properties(next_render PROPERTIES OUTPUT_NAME trance-render)
foreach(program next_trance next_tist next_render)
  target_compile_options(${program} PRIVATE $<$<CONFIG:Release>:/O1>)
endforeach()

add_test(NAME size COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:next_trance> -DMOST=5000000 -P ${CMAKE_CURRENT_SOURCE_DIR}/checks/size.cmake CONFIGURATIONS Release)

# What Blood does, to the bit: see golden/README.txt.
add_executable(next_golden checks/golden.cpp)
target_link_libraries(next_golden PRIVATE next_options next_visual next_show)
foreach(part random lang lang_fuzz patterns schema)
  add_test(NAME golden_${part} COMMAND next_golden ${CMAKE_CURRENT_SOURCE_DIR}/golden ${part})
endforeach()
