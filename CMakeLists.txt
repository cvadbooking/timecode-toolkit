cmake_minimum_required(VERSION 3.21)
project(timecode_toolkit VERSION 0.1.0 LANGUAGES C CXX)

include(GNUInstallDirs)

option(TIMECODE_BUILD_TESTS "Build core tests" ${PROJECT_IS_TOP_LEVEL})
option(TIMECODE_BUILD_TOOLS "Build command-line tools" ${PROJECT_IS_TOP_LEVEL})
option(TIMECODE_BUILD_FUZZ "Build libFuzzer parser targets" OFF)
option(TIMECODE_BUILD_QT "Build the Qt desktop adapter" OFF)
option(TIMECODE_BUILD_VST3 "Build the iPlug2 AUv2 and VST3 adapters" OFF)
option(TIMECODE_BUILD_WEB "Build the Emscripten web adapter" OFF)
option(TIMECODE_BUILD_LOCAL_BRIDGE "Build the native local bridge service" OFF)

add_library(timecode_core STATIC
  core/src/timecode.cpp
  core/src/ltc.cpp
  core/src/mtc.cpp
  core/src/bridge.cpp
  core/src/generator.cpp
)
add_library(timecode::core ALIAS timecode_core)
target_include_directories(timecode_core PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/core/include>
  "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
)
target_compile_features(timecode_core PUBLIC cxx_std_20)
set_target_properties(timecode_core PROPERTIES
  CXX_EXTENSIONS OFF
  POSITION_INDEPENDENT_CODE ON
  EXPORT_NAME core
)

if(MSVC)
  target_compile_options(timecode_core PRIVATE /W4 /permissive-)
else()
  target_compile_options(timecode_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(TIMECODE_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

if(TIMECODE_BUILD_FUZZ)
  add_subdirectory(tests/fuzz)
endif()

if(TIMECODE_BUILD_TOOLS)
  add_subdirectory(tools)
endif()

if(TIMECODE_BUILD_QT)
  add_subdirectory(adapters/qt)
endif()

if(TIMECODE_BUILD_LOCAL_BRIDGE)
  add_subdirectory(adapters/local-bridge)
endif()

if(TIMECODE_BUILD_VST3)
  add_subdirectory(adapters/vst3)
endif()

if(TIMECODE_BUILD_WEB)
  if(NOT EMSCRIPTEN)
    message(FATAL_ERROR "TIMECODE_BUILD_WEB requires an Emscripten toolchain")
  endif()
  add_subdirectory(adapters/web)
endif()

include(CMakePackageConfigHelpers)
configure_package_config_file(
  cmake/timecodeConfig.cmake.in
  ${CMAKE_CURRENT_BINARY_DIR}/timecodeConfig.cmake
  INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/timecode
)
write_basic_package_version_file(
  ${CMAKE_CURRENT_BINARY_DIR}/timecodeConfigVersion.cmake
  VERSION ${PROJECT_VERSION}
  COMPATIBILITY SameMinorVersion
)
install(TARGETS timecode_core EXPORT timecodeTargets
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(DIRECTORY core/include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT timecodeTargets
  FILE timecodeTargets.cmake
  NAMESPACE timecode::
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/timecode
)
install(FILES
  ${CMAKE_CURRENT_BINARY_DIR}/timecodeConfig.cmake
  ${CMAKE_CURRENT_BINARY_DIR}/timecodeConfigVersion.cmake
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/timecode
)
