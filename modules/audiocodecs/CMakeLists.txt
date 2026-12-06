oa_add_module(audiocodecs
  DEPENDS core
  SOURCES
    src/wav_io.cpp
  TEST_SOURCES
    test/test_audiocodecs.cpp
)

if(BUILD_OA_TESTS AND TARGET oa_test_audiocodecs)
  target_compile_definitions(oa_test_audiocodecs PRIVATE
    OA_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
endif()
