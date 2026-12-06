cmake_minimum_required(VERSION 3.16)
project(OpenAudio VERSION 0.6.0 LANGUAGES C CXX)

include(CTest)
include(${CMAKE_SOURCE_DIR}/cmake/OpenAudioOptions.cmake)
include(${CMAKE_SOURCE_DIR}/cmake/OpenAudioModule.cmake)

oa_expand_build_list()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# --- modules (order: deps first) ---
add_subdirectory(modules/core)

if(BUILD_oa_dsp)
  add_subdirectory(modules/dsp)
endif()
if(BUILD_oa_audiocodecs)
  add_subdirectory(modules/audiocodecs)
endif()
if(BUILD_oa_audioio)
  add_subdirectory(modules/audioio)
endif()
if(BUILD_oa_features)
  add_subdirectory(modules/features)
endif()
if(BUILD_oa_analysis)
  add_subdirectory(modules/analysis)
endif()
if(BUILD_oa_dnn)
  add_subdirectory(modules/dnn)
endif()
if(BUILD_oa_asr)
  add_subdirectory(modules/asr)
endif()
if(BUILD_oa_tts)
  add_subdirectory(modules/tts)
endif()
if(BUILD_oa_generation)
  add_subdirectory(modules/generation)
endif()
if(BUILD_oa_highgui)
  add_subdirectory(modules/highgui)
endif()
if(BUILD_oa_capi)
  add_subdirectory(modules/capi)
endif()
if(BUILD_oa_opencv_bridge)
  if(NOT WITH_OPENCV)
    message(FATAL_ERROR "opencv_bridge is in BUILD_LIST but WITH_OPENCV=OFF — enable -DWITH_OPENCV=ON")
  endif()
  add_subdirectory(modules/opencv_bridge)
endif()

oa_generate_umbrella_header()

# Expose generated umbrella + all module includes to consumers via INTERFACE
add_library(openaudio_interface INTERFACE)
target_include_directories(openaudio_interface INTERFACE
  $<BUILD_INTERFACE:${CMAKE_BINARY_DIR}/include>
)
foreach(m ${OA_ENABLED_MODULES})
  if(TARGET oa_${m})
    target_link_libraries(openaudio_interface INTERFACE oa_${m})
  endif()
endforeach()
add_library(OpenAudio::OpenAudio ALIAS openaudio_interface)

if(BUILD_oa_world)
  # Collect sources from enabled module targets is non-trivial; for v0.1 link an INTERFACE
  # named world that pulls all enabled libs (true amalgamation can come later).
  add_library(openaudio_world INTERFACE)
  foreach(m ${OA_ENABLED_MODULES})
    if(TARGET oa_${m})
      target_link_libraries(openaudio_world INTERFACE oa_${m})
    endif()
  endforeach()
  target_include_directories(openaudio_world INTERFACE
    $<BUILD_INTERFACE:${CMAKE_BINARY_DIR}/include>
  )
  add_library(OpenAudio::world ALIAS openaudio_world)
endif()

if(BUILD_OA_SAMPLES)
  add_subdirectory(samples)
endif()

if(BUILD_OA_TESTS)
  add_subdirectory(tests)
endif()

message(STATUS "OpenAudio ${PROJECT_VERSION} configured")
