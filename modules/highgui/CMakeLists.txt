oa_add_module(highgui
  DEPENDS audioio features dsp core
  SOURCES
    src/highgui.cpp
    src/deflate.cpp
    src/png_writer.cpp
)
