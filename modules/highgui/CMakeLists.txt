oa_add_module(highgui
  DEPENDS audioio features dsp core
  SOURCES
    src/highgui.cpp
  TEST_SOURCES
    test/test_highgui.cpp
)
