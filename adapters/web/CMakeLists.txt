if(NOT EMSCRIPTEN)
  message(FATAL_ERROR "The web adapter must be built with Emscripten")
endif()

find_program(NPM_EXECUTABLE npm REQUIRED)
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/node_modules/.bin/vite")
  message(FATAL_ERROR
    "Run 'npm ci' in adapters/web before configuring the web build")
endif()

add_custom_target(timecode_web_ui
  COMMAND "${NPM_EXECUTABLE}" run build --
          --outDir "${CMAKE_CURRENT_BINARY_DIR}/dist"
          --emptyOutDir
  WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
  COMMENT "Building React/Vite timecode UI"
  VERBATIM
)

add_executable(timecode_wasm timecode_wasm.cpp)
target_link_libraries(timecode_wasm PRIVATE timecode::core)
target_compile_features(timecode_wasm PRIVATE cxx_std_20)

set_target_properties(timecode_wasm PROPERTIES
  OUTPUT_NAME "timecode_wasm"
  SUFFIX ".js"
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/wasm-dist"
)

target_link_options(timecode_wasm PRIVATE
  "SHELL:-s WASM=1"
  "SHELL:-s MODULARIZE=1"
  "SHELL:-s EXPORT_ES6=1"
  "SHELL:-s ENVIRONMENT=worker"
  "SHELL:-s SINGLE_FILE=1"
  "SHELL:-s ALLOW_MEMORY_GROWTH=1"
  "SHELL:-s INITIAL_MEMORY=16777216"
  "SHELL:-s FILESYSTEM=0"
  "SHELL:-s MALLOC=emmalloc"
  "SHELL:-s NO_EXIT_RUNTIME=1"
  "SHELL:-s EXPORTED_FUNCTIONS=['_malloc','_free','_tc_create','_tc_destroy','_tc_process_input','_tc_render_output','_tc_process_midi','_tc_pop_midi','_tc_generator_start','_tc_generator_stop','_tc_generator_locate','_tc_get_status']"
  "SHELL:-s EXPORTED_RUNTIME_METHODS=['HEAPU8','HEAPU32','HEAPF32','HEAPF64']"
)

add_custom_target(timecode_web_bundle ALL
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different
          "${CMAKE_CURRENT_SOURCE_DIR}/audio-worklet.js"
          "${CMAKE_CURRENT_BINARY_DIR}/dist/audio-worklet.js"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different
          "${CMAKE_CURRENT_BINARY_DIR}/wasm-dist/timecode_wasm.js"
          "${CMAKE_CURRENT_BINARY_DIR}/dist/timecode_wasm.js"
  DEPENDS
    timecode_web_ui
    timecode_wasm
    "${CMAKE_CURRENT_SOURCE_DIR}/audio-worklet.js"
    "${CMAKE_CURRENT_SOURCE_DIR}/local-bridge.js"
  COMMENT "Assembling deployable timecode web bundle"
)

set(TIMECODE_EMSCRIPTEN_NOTICE_DIR "" CACHE PATH
  "Directory with the matching Emscripten LICENSE and AUTHORS if omitted by the toolchain distribution")
add_custom_target(timecode_npm_package
  COMMAND "${CMAKE_COMMAND}"
          "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}"
          "-DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/npm"
          "-DWASM=$<TARGET_FILE:timecode_wasm>"
          "-DPROJECT_LICENSE=${PROJECT_SOURCE_DIR}/LICENSE"
          "-DNOTICE_DIR=${TIMECODE_EMSCRIPTEN_NOTICE_DIR}"
          -P "${CMAKE_CURRENT_SOURCE_DIR}/sdk/stage.cmake"
  DEPENDS timecode_wasm
  COMMENT "Staging the browser SDK for npm pack"
  VERBATIM
)
