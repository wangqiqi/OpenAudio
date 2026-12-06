# OpenAudio build options (OpenCV-style)

set(OA_ALL_MODULES
  core
  dsp
  audiocodecs
  audioio
  features
  highgui
  analysis
  dnn
  asr
  tts
  generation
)

# Module dependency graph (depends-on listed modules)
set(OA_DEPS_dsp "core")
set(OA_DEPS_audiocodecs "core")
set(OA_DEPS_audioio "core")
set(OA_DEPS_features "dsp;core")
set(OA_DEPS_highgui "audioio;features;dsp;core")
set(OA_DEPS_analysis "features;dsp;core")
set(OA_DEPS_dnn "core")
set(OA_DEPS_asr "features;dnn;dsp;core")
set(OA_DEPS_tts "dnn;dsp;core")
set(OA_DEPS_generation "dnn;dsp;core")

set(OPENAUDIO_BUILD_LIST "core,dsp,audiocodecs,features"
  CACHE STRING "Comma-separated modules to build (OpenCV BUILD_LIST style)")

option(BUILD_oa_world "Build single libopenaudio_world" OFF)
option(BUILD_OA_TESTS "Build tests under tests/" ON)
option(BUILD_OA_SAMPLES "Build samples under samples/<module>/" ON)

option(WITH_MUFFT "Use muFFT in dsp (else built-in DFT)" OFF)
# audioio uses in-tree ALSA via dlopen(libasound.so.2); no vendored audio stack.

# Per-module BUILD_oa_<name> options (overridden by BUILD_LIST expansion)
foreach(m ${OA_ALL_MODULES})
  if(m STREQUAL "core")
    option(BUILD_oa_core "Build oa_core" ON)
  else()
    option(BUILD_oa_${m} "Build oa_${m}" OFF)
  endif()
endforeach()
