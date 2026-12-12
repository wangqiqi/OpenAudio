oa_add_sample(resample_stft
  GROUP dsp
  REQUIRES dsp core
  SOURCES resample_stft.cpp
  LIBS oa_dsp oa_core
)

oa_add_sample(filters_demo
  GROUP dsp
  REQUIRES dsp core
  SOURCES filters_demo.cpp
  LIBS oa_dsp oa_core
)

oa_add_sample(stream_roundtrip
  GROUP dsp
  REQUIRES dsp core
  SOURCES stream_roundtrip.cpp
  LIBS oa_dsp oa_core
)

oa_add_sample(griffin_lim_demo
  GROUP dsp
  REQUIRES audiocodecs dsp core
  SOURCES griffin_lim_demo.cpp
  LIBS oa_audiocodecs oa_dsp oa_core
)

oa_add_sample(time_stretch_demo
  GROUP dsp
  REQUIRES analysis features audiocodecs dsp core
  SOURCES time_stretch_demo.cpp
  LIBS oa_analysis oa_features oa_audiocodecs oa_dsp oa_core
)
