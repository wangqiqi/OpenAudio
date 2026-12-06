oa_add_sample(analyze_speech
  GROUP analysis
  REQUIRES analysis features audiocodecs dsp core
  SOURCES analyze_speech.cpp
  LIBS oa_analysis oa_features oa_audiocodecs oa_dsp oa_core
)
