configure_file(
  ${CMAKE_CURRENT_SOURCE_DIR}/include/oa/core/version.hpp.in
  ${PROJECT_BINARY_DIR}/include/oa/core/version.hpp
  @ONLY
)

oa_add_module(core
  SOURCES
    src/audio_buffer.cpp
    src/log.cpp
    src/ops.cpp
    src/parallel.cpp
)

# Generated oa/core/version.hpp lives in the build tree.
target_include_directories(oa_core PUBLIC
  $<BUILD_INTERFACE:${PROJECT_BINARY_DIR}/include>
)
