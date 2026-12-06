oa_add_module(capi
  DEPENDS core audiocodecs features dsp
  SOURCES
    src/oa_status.cpp
    src/oa_audio.cpp
    src/oa_codecs.cpp
    src/oa_features.cpp
)

# C consumers need the build-tree generated version.hpp transitively via oa_core.
target_include_directories(oa_capi PUBLIC
  $<BUILD_INTERFACE:${CMAKE_BINARY_DIR}/include>
)
