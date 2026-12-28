# cmake -DPROGRAM=trance.exe -DMOST=5000000 -P size.cmake
file(SIZE "${PROGRAM}" bytes)
message("${PROGRAM}: ${bytes} bytes, at most ${MOST}")
if(bytes GREATER MOST)
  message(FATAL_ERROR "too large; next/checks/size.py says what it is made of")
endif()
