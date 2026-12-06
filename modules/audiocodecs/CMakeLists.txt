set(_audiocodecs_sources
  src/wav_io.cpp
  src/miniaudio_decode.cpp
)

oa_add_module(audiocodecs
  DEPENDS core
  SOURCES ${_audiocodecs_sources}
  TEST_SOURCES
    test/test_audiocodecs.cpp
)

if(WITH_MINIAUDIO AND TARGET oa_miniaudio)
  target_link_libraries(oa_audiocodecs PUBLIC oa_miniaudio)
  target_compile_definitions(oa_audiocodecs PUBLIC OA_WITH_MINIAUDIO=1)
endif()

if(BUILD_OA_TESTS AND TARGET oa_test_audiocodecs)
  target_compile_definitions(oa_test_audiocodecs PRIVATE
    OA_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
endif()
