next_part(entrain HOT entrain.cpp kernel_sse2.cpp kernel_avx.cpp)
set_source_files_properties(kernel_avx.cpp PROPERTIES COMPILE_OPTIONS "/arch:AVX")
