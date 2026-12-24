# The author-facing --preview_frames surface: same seed repeats, another seed differs,
# only the requested frames run, and a malformed source fails with its location.
set(source "${CMAKE_CURRENT_BINARY_DIR}/preview-test.pattern")
file(WRITE "${source}"
  "v4;\nparallel for 64 {\n  parallel every 4 { image either zoom 0 -> 0.2; }\n}\n")
foreach(run IN ITEMS a b c)
  set(seed 42)
  if(run STREQUAL "c")
    set(seed 43)
  endif()
  execute_process(
    COMMAND "${TRANCE}" --pattern=${source} --preview_frames=128 --preview_seed=${seed}
    OUTPUT_VARIABLE trace_${run} ERROR_VARIABLE error RESULT_VARIABLE result TIMEOUT 30)
  if(NOT result EQUAL 0)
    message(FATAL_ERROR "preview failed: ${error}")
  endif()
endforeach()
if(NOT trace_a STREQUAL trace_b)
  message(FATAL_ERROR "equal seeds must give equal traces")
endif()
if(trace_a STREQUAL trace_c)
  message(FATAL_ERROR "the seed must reach the pattern's random choices")
endif()
if(NOT trace_a MATCHES "\n127 draw-image " OR trace_a MATCHES "\n128 ")
  message(FATAL_ERROR "preview must run exactly the requested frames")
endif()
file(WRITE "${source}" "v4;\nparallel for 8 {\n  image primary zoom [.];\n}\n")
execute_process(COMMAND "${TRANCE}" --pattern=${source} --preview_frames=8
  OUTPUT_VARIABLE output ERROR_VARIABLE error RESULT_VARIABLE result TIMEOUT 30)
if(NOT result EQUAL 1 OR NOT error MATCHES "line 3")
  message(FATAL_ERROR "malformed source must fail with its location: ${result} ${error}")
endif()
file(REMOVE "${source}")
