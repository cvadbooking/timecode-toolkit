add_executable(timecode_cli timecode_cli.cpp)
target_link_libraries(timecode_cli PRIVATE timecode::core)
target_compile_features(timecode_cli PRIVATE cxx_std_20)
install(TARGETS timecode_cli RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
