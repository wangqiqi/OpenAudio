oa_add_module(audiocodecs
  DEPENDS core
  SOURCES
    src/wav_io.cpp
    src/mp3_io.cpp
    src/ogg_io.cpp
    src/format.cpp
)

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
