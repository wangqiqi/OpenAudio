oa_add_module(asr
  DEPENDS analysis dnn dsp core
  SOURCES
    src/asr.cpp
    src/moonshine.cpp
    src/sherpa.cpp
    src/sherpa_stream.cpp
    src/whisper_decode.cpp
    src/whisper_frontend.cpp
)
