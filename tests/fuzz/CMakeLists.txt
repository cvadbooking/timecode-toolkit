if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  message(FATAL_ERROR "TIMECODE_BUILD_FUZZ requires Clang/libFuzzer")
endif()

add_executable(timecode_parser_fuzz parser_fuzz.cpp)
target_link_libraries(timecode_parser_fuzz PRIVATE timecode::core)
target_compile_options(timecode_parser_fuzz PRIVATE
  -fsanitize=fuzzer,address,undefined
)
target_link_options(timecode_parser_fuzz PRIVATE
  -fsanitize=fuzzer,address,undefined
)
