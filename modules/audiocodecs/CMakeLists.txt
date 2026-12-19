oa_add_module(audiocodecs
  DEPENDS core
  SOURCES
    src/wav_io.cpp
    src/mp3_io.cpp
    src/ogg_io.cpp
    src/format.cpp
)
