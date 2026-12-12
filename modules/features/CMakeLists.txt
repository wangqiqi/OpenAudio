oa_add_module(features
  DEPENDS dsp core
  SOURCES
    src/mel.cpp
    src/mfcc.cpp
    src/simd.cpp
    src/spectral.cpp
)
