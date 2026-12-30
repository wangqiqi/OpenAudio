oa_add_module(audiocodecs
  DEPENDS core
  SOURCES
    src/wav_io.cpp
    src/aiff_io.cpp
    src/mp3_io.cpp
    src/ogg_io.cpp
    src/format.cpp
    src/stream.cpp
)

# Shared internal atomic-write helper (internal/oa_internal/) — PRIVATE,
# never installed, never part of the public API.
target_include_directories(oa_audiocodecs PRIVATE ${PROJECT_SOURCE_DIR}/internal)

# Optional FLAC support: libFLAC (BSD-3) links privately and never surfaces
# in public headers (AGENTS.md hard rule 3). Default build stays clean.
if(WITH_FLAC)
  find_path(OA_FLAC_INCLUDE_DIR FLAC/stream_decoder.h
    HINTS "${FLAC_ROOT}/include" "${FLAC_ROOT}")
  find_library(OA_FLAC_LIB
    NAMES FLAC flac
    HINTS "${FLAC_ROOT}/lib" "${FLAC_ROOT}/lib64" "${FLAC_ROOT}")
  if(NOT OA_FLAC_INCLUDE_DIR OR NOT OA_FLAC_LIB)
    message(FATAL_ERROR
      "WITH_FLAC is ON but libFLAC was not found.\n"
      "  - point -DFLAC_ROOT=<prefix with include/FLAC/... and lib/libFLAC>\n"
      "  - or install the dev package: sudo apt install libflac-dev")
  endif()
  target_sources(oa_audiocodecs PRIVATE src/flac_io.cpp)
  target_include_directories(oa_audiocodecs PRIVATE "${OA_FLAC_INCLUDE_DIR}")
  target_link_libraries(oa_audiocodecs PRIVATE "${OA_FLAC_LIB}")
  # PUBLIC so tests can enable the FLAC cases too (same convention as
  # OA_HAVE_MODULE_*); it is a build-feature flag, not third-party leakage.
  target_compile_definitions(oa_audiocodecs PUBLIC OA_HAVE_FLAC=1)
  message(STATUS "audiocodecs: FLAC support ON (${OA_FLAC_LIB})")
endif()

# Optional Opus support: libopus (BSD-3) links privately; the Ogg container
# layer is in-tree (see src/opus_io.cpp). Default build stays clean.
if(WITH_OPUS)
  find_path(OA_OPUS_INCLUDE_DIR opus/opus.h
    HINTS "${OPUS_ROOT}/include" "${OPUS_ROOT}")
  find_library(OA_OPUS_LIB
    NAMES opus
    HINTS "${OPUS_ROOT}/lib" "${OPUS_ROOT}/lib64" "${OPUS_ROOT}")
  if(NOT OA_OPUS_INCLUDE_DIR OR NOT OA_OPUS_LIB)
    message(FATAL_ERROR
      "WITH_OPUS is ON but libopus was not found.\n"
      "  - point -DOPUS_ROOT=<prefix with include/opus/opus.h and lib/libopus>\n"
      "  - or install the dev package: sudo apt install libopus-dev")
  endif()
  target_sources(oa_audiocodecs PRIVATE src/opus_io.cpp)
  target_include_directories(oa_audiocodecs PRIVATE "${OA_OPUS_INCLUDE_DIR}")
  target_link_libraries(oa_audiocodecs PRIVATE "${OA_OPUS_LIB}")
  target_compile_definitions(oa_audiocodecs PUBLIC OA_HAVE_OPUS=1)
  message(STATUS "audiocodecs: Opus support ON (${OA_OPUS_LIB})")
endif()
