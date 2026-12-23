# OpenAudio build options (OpenCV-style)

set(OA_ALL_MODULES
  core
  annotation
  dsp
  audiocodecs
  audioio
  features
  highgui
  gui
  analysis
  dnn
  asr
  tts
  generation
  capi
  opencv_bridge
)

# Module dependency graph (depends-on listed modules)
set(OA_DEPS_dsp "core")
set(OA_DEPS_audiocodecs "core")
set(OA_DEPS_audioio "core")
set(OA_DEPS_features "dsp;core")
set(OA_DEPS_highgui "audioio;features;dsp;core")  # dsp is transitive (via features' public headers), kept for direct-type visibility
set(OA_DEPS_annotation "core")
set(OA_DEPS_gui "annotation;core")
set(OA_DEPS_analysis "dnn;features;dsp;core")
set(OA_DEPS_dnn "core")
set(OA_DEPS_asr "analysis;dnn;dsp;core")
set(OA_DEPS_tts "dnn;core")
set(OA_DEPS_generation "core")  # stub: only core today; dnn/dsp re-added when a real model backend lands
set(OA_DEPS_capi "analysis;features;audiocodecs;dsp;core")
set(OA_DEPS_opencv_bridge "core")

set(OPENAUDIO_BUILD_LIST "core,annotation,dsp,audiocodecs,features,analysis,capi,gui"
  CACHE STRING "Comma-separated modules to build (OpenCV BUILD_LIST style)")

option(OPENAUDIO_CAPI_SHARED "Build liboa_capi as a shared library (ctypes / bindings)" ON)

option(BUILD_oa_world "Build single libopenaudio_world" OFF)
option(BUILD_OA_TESTS "Build tests under tests/" ON)
option(BUILD_OA_FUZZ "Build libFuzzer engine targets under tests/fuzz/ (clang + -fsanitize=fuzzer; OFF keeps the corpus replay test only)" OFF)
option(BUILD_OA_SAMPLES "Build samples under samples/<module>/" ON)
option(BUILD_OA_BENCH "Build bench/ performance executables" OFF)

option(WITH_OPENCV "Build optional oa_opencv_bridge (Image/Spectrogram/AudioBuffer ↔ cv::Mat)" OFF)
# Optional inference backend: ONNX Runtime stays out of the default build and
# behind a private .cpp. Point ONNXRUNTIME_ROOT at an extracted ORT release.
option(WITH_ONNXRUNTIME "Build the onnxruntime dnn backend (needs ONNXRUNTIME_ROOT)" OFF)
set(ONNXRUNTIME_ROOT "" CACHE PATH "Extracted onnxruntime release (include/ + lib/)")
# audioio uses in-tree ALSA via dlopen(libasound.so.2); no vendored audio stack.

# Optional audio codecs (BSD-licensed libs, owner decision 2026-12-19: BSD /
# Apache are allowed as optional WITH_* while the default stack stays
# PD/MIT/MIT-0 with zero external dependencies). Implementations live behind
# private .cpp files and never surface in public headers.
option(WITH_FLAC "Link libFLAC (BSD-3) into audiocodecs for FLAC decode/encode (needs FLAC_ROOT or system libflac-dev)" OFF)
set(FLAC_ROOT "" CACHE PATH "libFLAC prefix (include/ + lib/); empty = probe system paths")
option(WITH_OPUS "Link libopus (BSD-3) into audiocodecs for Opus decode/encode (needs OPUS_ROOT or system libopus-dev)" OFF)
set(OPUS_ROOT "" CACHE PATH "libopus prefix (include/ + lib/); empty = probe system paths")

# WITH_OPENCV implies listing opencv_bridge if the user did not already.
if(WITH_OPENCV)
  string(FIND ",${OPENAUDIO_BUILD_LIST}," ",opencv_bridge," _oa_has_cvbridge)
  if(_oa_has_cvbridge EQUAL -1)
    set(OPENAUDIO_BUILD_LIST "${OPENAUDIO_BUILD_LIST},opencv_bridge"
      CACHE STRING "Comma-separated modules to build (OpenCV BUILD_LIST style)" FORCE)
  endif()
endif()

# Per-module BUILD_oa_<name> options (overridden by BUILD_LIST expansion)
foreach(m ${OA_ALL_MODULES})
  if(m STREQUAL "core")
    option(BUILD_oa_core "Build oa_core" ON)
  else()
    option(BUILD_oa_${m} "Build oa_${m}" OFF)
  endif()
endforeach()
