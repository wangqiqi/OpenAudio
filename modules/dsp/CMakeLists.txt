oa_add_module(dsp
  DEPENDS core
  SOURCES
    src/fft.cpp
    src/simd.cpp
    src/filters.cpp
    src/resample.cpp
    src/stft.cpp
    src/stft_stream.cpp
    src/time_stretch.cpp
    src/griffin_lim.cpp
)
