include(${PROJECT_SOURCE_DIR}/cmake/OpenAudioSamples.cmake)

message(STATUS "OpenAudio samples list: ${OPENAUDIO_SAMPLES_LIST}")

add_subdirectory(core)
add_subdirectory(dsp)
add_subdirectory(audiocodecs)
add_subdirectory(features)
add_subdirectory(analysis)
add_subdirectory(audioio)
add_subdirectory(highgui)
add_subdirectory(dnn)
add_subdirectory(asr)
add_subdirectory(capi)
