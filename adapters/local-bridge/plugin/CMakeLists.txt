add_library(timecode_ipc_plugin STATIC
  ipc_plugin_client.cpp
  ipc_plugin_client.hpp
)
add_library(timecode::ipc_plugin ALIAS timecode_ipc_plugin)
target_compile_features(timecode_ipc_plugin PUBLIC cxx_std_20)
target_include_directories(timecode_ipc_plugin PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${CMAKE_CURRENT_SOURCE_DIR}/../include"
)
target_link_libraries(timecode_ipc_plugin PUBLIC timecode::core)
set_target_properties(timecode_ipc_plugin PROPERTIES
  CXX_EXTENSIONS OFF
  POSITION_INDEPENDENT_CODE ON
)

if(MSVC)
  target_compile_options(timecode_ipc_plugin PRIVATE /W4 /permissive-)
else()
  target_compile_options(timecode_ipc_plugin PRIVATE
    -Wall -Wextra -Wpedantic
  )
endif()
