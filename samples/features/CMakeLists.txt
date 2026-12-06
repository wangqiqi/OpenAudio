oa_add_sample(read_mel
  GROUP features
  REQUIRES features audiocodecs dsp core
  SOURCES read_mel.cpp
  LIBS oa_features oa_audiocodecs oa_dsp oa_core
)

oa_add_sample(mfcc_print
  GROUP features
  REQUIRES features dsp core
  SOURCES mfcc_print.cpp
  LIBS oa_features oa_dsp oa_core
)
