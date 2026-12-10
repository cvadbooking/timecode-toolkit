find_program(EM_CONFIG em-config REQUIRED)
execute_process(
  COMMAND "${EM_CONFIG}" EMSCRIPTEN_ROOT
  OUTPUT_VARIABLE emscripten_root
  OUTPUT_STRIP_TRAILING_WHITESPACE
  COMMAND_ERROR_IS_FATAL ANY
)
if(NOT NOTICE_DIR)
  set(NOTICE_DIR "${emscripten_root}")
endif()

file(MAKE_DIRECTORY "${OUTPUT}/licenses")
file(COPY
  "${SOURCE}/sdk/package.json" "${SOURCE}/sdk/index.js"
  "${SOURCE}/sdk/index.d.ts" "${SOURCE}/sdk/README.md"
  "${SOURCE}/audio-worklet.js" "${WASM}" "${PROJECT_LICENSE}"
  DESTINATION "${OUTPUT}"
)
configure_file("${NOTICE_DIR}/LICENSE" "${OUTPUT}/licenses/emscripten.txt" COPYONLY)
configure_file("${NOTICE_DIR}/AUTHORS" "${OUTPUT}/licenses/emscripten-authors.txt" COPYONLY)
configure_file("${emscripten_root}/system/lib/libc/musl/COPYRIGHT"
  "${OUTPUT}/licenses/musl.txt" COPYONLY)
foreach(library IN ITEMS libcxx libcxxabi compiler-rt llvm-libc libunwind)
  configure_file("${emscripten_root}/system/lib/${library}/LICENSE.TXT"
    "${OUTPUT}/licenses/${library}.txt" COPYONLY)
endforeach()
