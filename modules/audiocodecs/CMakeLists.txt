oa_add_module(audiocodecs
  DEPENDS core
  SOURCES
    src/wav_io.cpp
  TEST_SOURCES
    test/test_audiocodecs.cpp
)
