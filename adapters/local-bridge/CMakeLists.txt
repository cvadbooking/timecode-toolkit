cmake_minimum_required(VERSION 3.21)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(timecode_local_bridge VERSION 0.1.0 LANGUAGES CXX)
endif()

if(NOT APPLE)
  message(FATAL_ERROR "The local bridge currently supports macOS only")
endif()

if(POLICY CMP0167)
  cmake_policy(SET CMP0167 NEW)
endif()
find_package(Boost 1.75 REQUIRED)
find_package(Threads REQUIRED)
find_library(COREFOUNDATION_FRAMEWORK CoreFoundation REQUIRED)
find_library(COREMIDI_FRAMEWORK CoreMIDI REQUIRED)

get_filename_component(TIMECODE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
if(NOT TARGET timecode::core)
  add_library(timecode_local_bridge_core STATIC
    "${TIMECODE_ROOT}/core/src/timecode.cpp"
    "${TIMECODE_ROOT}/core/src/ltc.cpp"
    "${TIMECODE_ROOT}/core/src/mtc.cpp"
    "${TIMECODE_ROOT}/core/src/bridge.cpp"
    "${TIMECODE_ROOT}/core/src/generator.cpp"
  )
  add_library(timecode::core ALIAS timecode_local_bridge_core)
  target_include_directories(timecode_local_bridge_core PUBLIC
    "${TIMECODE_ROOT}/core/include"
  )
  target_compile_features(timecode_local_bridge_core PUBLIC cxx_std_20)
  set_target_properties(timecode_local_bridge_core PROPERTIES
    CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON
  )
endif()

add_subdirectory(plugin)

add_executable(timecode-local-bridge src/main.cpp)
target_compile_features(timecode-local-bridge PRIVATE cxx_std_20)
target_include_directories(timecode-local-bridge PRIVATE include)
target_link_libraries(timecode-local-bridge PRIVATE
  timecode::core
  Boost::headers
  Threads::Threads
  "${COREFOUNDATION_FRAMEWORK}"
  "${COREMIDI_FRAMEWORK}"
)
target_compile_definitions(timecode-local-bridge PRIVATE
  BOOST_ERROR_CODE_HEADER_ONLY
)
set_target_properties(timecode-local-bridge PROPERTIES CXX_EXTENSIONS OFF)
target_compile_options(timecode-local-bridge PRIVATE
  -Wall -Wextra -Wpedantic
)

find_program(NPM_EXECUTABLE npm)
set(TIMECODE_BRIDGE_WEB_DIST "${CMAKE_CURRENT_BINARY_DIR}/web-dist")
if(NPM_EXECUTABLE AND
   EXISTS "${TIMECODE_ROOT}/adapters/web/node_modules/.bin/vite")
  add_custom_target(timecode-local-bridge-web
    COMMAND "${NPM_EXECUTABLE}" run build --
            --outDir "${TIMECODE_BRIDGE_WEB_DIST}"
            --emptyOutDir
    WORKING_DIRECTORY "${TIMECODE_ROOT}/adapters/web"
    COMMENT "Building Local Bridge React UI"
    VERBATIM
  )
  add_dependencies(timecode-local-bridge timecode-local-bridge-web)
  target_compile_definitions(timecode-local-bridge PRIVATE
    TIMECODE_BRIDGE_DEFAULT_WEB_ROOT="${TIMECODE_BRIDGE_WEB_DIST}"
  )
endif()

option(TIMECODE_LOCAL_BRIDGE_TESTS "Build local bridge tests" ON)
if(TIMECODE_LOCAL_BRIDGE_TESTS)
  enable_testing()
  add_executable(timecode-local-bridge-protocol-test tests/protocol_test.cpp)
  target_compile_features(timecode-local-bridge-protocol-test PRIVATE cxx_std_20)
  target_include_directories(timecode-local-bridge-protocol-test PRIVATE include)
  set_target_properties(timecode-local-bridge-protocol-test PROPERTIES
    CXX_EXTENSIONS OFF
  )
  add_test(NAME local_bridge_protocol
           COMMAND timecode-local-bridge-protocol-test)

  add_executable(timecode-local-bridge-client-smoke
    tests/plugin_client_smoke.cpp
  )
  target_compile_features(timecode-local-bridge-client-smoke PRIVATE cxx_std_20)
  target_link_libraries(timecode-local-bridge-client-smoke PRIVATE
    timecode::ipc_plugin
  )
endif()

include(GNUInstallDirs)
install(TARGETS timecode-local-bridge
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
if(TARGET timecode-local-bridge-web)
  install(DIRECTORY "${TIMECODE_BRIDGE_WEB_DIST}/"
          DESTINATION "${CMAKE_INSTALL_DATADIR}/timecode-local-bridge/web")
endif()
install(FILES
  packaging/com.remoto.timecode-local-bridge.plist.in
  packaging/Info.plist.in
  DESTINATION "${CMAKE_INSTALL_DATADIR}/timecode-local-bridge/packaging"
)
