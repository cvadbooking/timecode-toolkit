cmake_minimum_required(VERSION 3.21)

find_package(Qt6 6.2 REQUIRED COMPONENTS Widgets Multimedia)

option(TIMECODE_QT_ENABLE_RTMIDI "Enable RtMidi support in the Qt adapter" ON)
set(TIMECODE_QT_RTMIDI_ROOT "" CACHE PATH "Optional RtMidi installation prefix")

set(TIMECODE_QT_HAS_RTMIDI OFF)
set(TIMECODE_QT_RTMIDI_TARGET "")
if(TIMECODE_QT_ENABLE_RTMIDI)
  find_package(RtMidi CONFIG QUIET HINTS "${TIMECODE_QT_RTMIDI_ROOT}")
  foreach(candidate RtMidi::rtmidi RtMidi::RtMidi rtmidi)
    if(TARGET ${candidate})
      set(TIMECODE_QT_RTMIDI_TARGET ${candidate})
      set(TIMECODE_QT_HAS_RTMIDI ON)
      break()
    endif()
  endforeach()

  if(NOT TIMECODE_QT_HAS_RTMIDI)
    find_path(TIMECODE_QT_RTMIDI_INCLUDE_DIR RtMidi.h
      HINTS "${TIMECODE_QT_RTMIDI_ROOT}"
      PATH_SUFFIXES include rtmidi
    )
    find_library(TIMECODE_QT_RTMIDI_LIBRARY
      NAMES rtmidi RtMidi
      HINTS "${TIMECODE_QT_RTMIDI_ROOT}"
      PATH_SUFFIXES lib lib64
    )
    if(TIMECODE_QT_RTMIDI_INCLUDE_DIR AND TIMECODE_QT_RTMIDI_LIBRARY)
      add_library(timecode_qt_rtmidi UNKNOWN IMPORTED)
      set_target_properties(timecode_qt_rtmidi PROPERTIES
        IMPORTED_LOCATION "${TIMECODE_QT_RTMIDI_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${TIMECODE_QT_RTMIDI_INCLUDE_DIR}"
      )
      set(TIMECODE_QT_RTMIDI_TARGET timecode_qt_rtmidi)
      set(TIMECODE_QT_HAS_RTMIDI ON)
    endif()
  endif()
endif()

qt_add_executable(timecode_qt
  src/main.cpp
  src/mainwindow.cpp
  src/mainwindow.hpp
  src/audioengine.cpp
  src/audioengine.hpp
  src/midiengine.cpp
  src/midiengine.hpp
)

target_compile_features(timecode_qt PRIVATE cxx_std_20)
target_link_libraries(timecode_qt PRIVATE
  timecode::core
  Qt6::Widgets
  Qt6::Multimedia
)
target_compile_definitions(timecode_qt PRIVATE
  TIMECODE_QT_HAS_RTMIDI=$<BOOL:${TIMECODE_QT_HAS_RTMIDI}>
)
if(TIMECODE_QT_HAS_RTMIDI)
  target_link_libraries(timecode_qt PRIVATE ${TIMECODE_QT_RTMIDI_TARGET})
  message(STATUS "Qt adapter: RtMidi enabled")
else()
  message(STATUS "Qt adapter: RtMidi not found; building audio-only UI")
endif()

set_target_properties(timecode_qt PROPERTIES
  AUTOMOC ON
  MACOSX_BUNDLE ON
  WIN32_EXECUTABLE ON
)

if(MSVC)
  target_compile_options(timecode_qt PRIVATE /W4 /permissive-)
else()
  target_compile_options(timecode_qt PRIVATE -Wall -Wextra -Wpedantic)
endif()
