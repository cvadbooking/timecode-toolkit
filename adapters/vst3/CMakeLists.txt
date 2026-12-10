set(IPLUG2_DIR "" CACHE PATH "Path to an iPlug2 checkout")

if(NOT IPLUG2_DIR)
  message(FATAL_ERROR
    "Plugin builds require IPLUG2_DIR to point to an iPlug2 checkout")
endif()

if(NOT EXISTS "${IPLUG2_DIR}/iPlug2.cmake")
  message(FATAL_ERROR
    "IPLUG2_DIR does not contain iPlug2.cmake: ${IPLUG2_DIR}")
endif()

# iPlug2's CMake support is intentionally supplied by the user's checkout.
# This adapter neither downloads nor pins the framework or the Steinberg SDK.
include("${IPLUG2_DIR}/iPlug2.cmake")
find_package(iPlug2 REQUIRED)

iplug_add_plugin(TimecodeToolkitVST3
  SOURCES
    TimecodeToolkitVST3.cpp
    TimecodeToolkitVST3.h
    config.h
  RESOURCES
    resources/fonts/Roboto-Regular.ttf
    resources/fonts/OFL.txt
    resources/fonts/NOTICE.txt
  FORMATS VST3 AU
  LINK timecode::core
  UI IGRAPHICS
)

if(TARGET timecode_ipc_plugin)
  target_link_libraries(TimecodeToolkitVST3-vst3 PRIVATE timecode::ipc_plugin)
  target_link_libraries(TimecodeToolkitVST3-au PRIVATE timecode::ipc_plugin)
  target_compile_definitions(TimecodeToolkitVST3-vst3 PRIVATE
    TIMECODE_LOCAL_BRIDGE=1
  )
  target_compile_definitions(TimecodeToolkitVST3-au PRIVATE
    TIMECODE_LOCAL_BRIDGE=1
  )
endif()

if(APPLE AND TARGET TimecodeToolkitVST3-au)
  find_library(COREFOUNDATION_FRAMEWORK CoreFoundation REQUIRED)
  target_link_libraries(TimecodeToolkitVST3-au PRIVATE
    "${COREFOUNDATION_FRAMEWORK}"
  )
endif()
