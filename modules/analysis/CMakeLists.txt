oa_add_module(analysis
  DEPENDS dnn features dsp core
  SOURCES
    src/analysis.cpp
    src/level.cpp
    src/spectral_analysis.cpp
    src/vad_neural.cpp
)
