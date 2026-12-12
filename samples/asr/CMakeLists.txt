oa_add_sample(transcribe_wav
  GROUP asr
  REQUIRES asr dnn dsp audiocodecs core
  SOURCES transcribe_wav.cpp
  LIBS oa_asr oa_dnn oa_dsp oa_audiocodecs oa_core
)