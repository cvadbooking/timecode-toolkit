cmake_minimum_required(VERSION 3.21)
project(timecode_consumer LANGUAGES CXX)

set(TIMECODE_SOURCE_DIR "" CACHE PATH "Use a local timecode-toolkit source tree instead of an installed package")
if(TIMECODE_SOURCE_DIR)
  include(FetchContent)
  FetchContent_Declare(timecode_toolkit SOURCE_DIR "${TIMECODE_SOURCE_DIR}")
  FetchContent_MakeAvailable(timecode_toolkit)
else()
  find_package(timecode 0.1 CONFIG REQUIRED)
endif()

add_executable(timecode_consumer main.cpp)
target_link_libraries(timecode_consumer PRIVATE timecode::core)

enable_testing()
add_test(NAME timecode_consumer COMMAND timecode_consumer)
