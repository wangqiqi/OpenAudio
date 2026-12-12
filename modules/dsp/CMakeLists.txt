oa_add_module(dsp
  DEPENDS core
  SOURCES
    src/fft.cpp
    src/filters.cpp
    src/resample.cpp
    src/stft.cpp
    src/stft_stream.cpp
    src/griffin_lim.cpp
)
