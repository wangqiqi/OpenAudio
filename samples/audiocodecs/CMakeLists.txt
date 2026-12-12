oa_add_sample(wav_roundtrip
  GROUP audiocodecs
  REQUIRES audiocodecs core
  SOURCES wav_roundtrip.cpp
  LIBS oa_audiocodecs oa_core
)

oa_add_sample(wav_formats
  GROUP audiocodecs
  REQUIRES audiocodecs core
  SOURCES wav_formats.cpp
  LIBS oa_audiocodecs oa_core
)
