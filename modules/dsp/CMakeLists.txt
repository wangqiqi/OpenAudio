oa_add_module(dsp
  DEPENDS core
  SOURCES
    src/resample.cpp
    src/stft.cpp
  TEST_SOURCES
    test/test_dsp.cpp
)
