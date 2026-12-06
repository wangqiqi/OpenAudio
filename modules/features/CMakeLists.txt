oa_add_module(features
  DEPENDS dsp core
  SOURCES
    src/mel.cpp
    src/mfcc.cpp
  TEST_SOURCES
    test/test_features.cpp
)
