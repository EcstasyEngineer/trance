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

# In the CMakeLists.txt of a part: next_part(NAME [HOT] SOURCES.. [USES other parts and Windows libraries..])
# HOT is for what runs for every frame, pixel or sample.
function(next_part name)
  cmake_parse_arguments(P "HOT" "" "USES" ${ARGN})
  add_library(next_${name} STATIC ${P_UNPARSED_ARGUMENTS})
  target_link_libraries(next_${name} PUBLIC next_options ${P_USES})
  set_property(GLOBAL APPEND PROPERTY next_parts next_${name})
  target_compile_options(next_${name} PRIVATE $<$<CONFIG:Release>:$<IF:$<BOOL:${P_HOT}>,/O2,/O1>>)
endfunction()

# Each folder says itself what it is made of, so that packages can grow without touching this file.
file(GLOB parts CONFIGURE_DEPENDS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} */CMakeLists.txt)
foreach(part ${parts})
  get_filename_component(folder ${part} DIRECTORY)
  add_subdirectory(${folder})
endforeach()
get_property(next_parts GLOBAL PROPERTY next_parts)

# The three programs. NAME is the file's, and `what` is what Windows shows of it.
function(next_program target name what)
  configure_file(icon/program.rc.in ${CMAKE_CURRENT_BINARY_DIR}/${name}.rc @ONLY)
  target_sources(${target} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/${name}.rc)
  set_target_properties(${target} PROPERTIES OUTPUT_NAME ${name})
  target_compile_options(${target} PRIVATE $<$<AND:$<CONFIG:Release>,$<COMPILE_LANGUAGE:CXX>>:/O1>)
endfunction()
add_executable(next_trance WIN32 trance/main.cpp icon/trance.manifest)
target_link_libraries(next_trance PRIVATE next_real)
target_link_options(next_trance PRIVATE /ENTRY:wmainCRTStartup)
next_program(next_trance trance "trance")
add_executable(next_tist tist/main.cpp tist/tist.manifest)
target_link_libraries(next_tist PRIVATE next_console)
next_program(next_tist tist "Steers trance")
add_executable(next_render film/main.cpp icon/trance.manifest)
target_link_libraries(next_render PRIVATE next_studio)
next_program(next_render trance-render "Makes films of trance shows")
# Not for others: `measure`, the player drawing into a picture that is never shown, and what that costs.
add_executable(next_measure trance/measure.cpp icon/trance.manifest)
target_link_libraries(next_measure PRIVATE next_real)
set_target_properties(next_measure PROPERTIES OUTPUT_NAME measure)

add_test(NAME size COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:next_trance> -DMOST=5000000 -P ${CMAKE_CURRENT_SOURCE_DIR}/checks/size.cmake CONFIGURATIONS Release)

# What Blood does, to the bit: see golden/README.txt. checks/golden_NAME.cpp is the test golden_NAME.
file(GLOB goldens CONFIGURE_DEPENDS checks/golden_*.cpp)
add_executable(next_golden checks/golden.cpp checks/headers.cpp ${goldens})
target_link_libraries(next_golden PRIVATE next_options ${next_parts})
foreach(file ${goldens})
  get_filename_component(name ${file} NAME_WE)
  string(REPLACE golden_ "" part ${name})
  add_test(NAME ${name} COMMAND next_golden ${CMAKE_CURRENT_SOURCE_DIR}/golden ${part})
endforeach()
