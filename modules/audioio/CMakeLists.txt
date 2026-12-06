set(_oa_audioio_sources
  src/audioio.cpp
)

if(WIN32)
  list(APPEND _oa_audioio_sources src/backend_wasapi.cpp)
elseif(APPLE)
  list(APPEND _oa_audioio_sources src/backend_coreaudio.cpp)
elseif(UNIX)
  list(APPEND _oa_audioio_sources src/alsa_dyn.cpp src/backend_alsa.cpp)
else()
  list(APPEND _oa_audioio_sources src/backend_null.cpp)
endif()

oa_add_module(audioio
  DEPENDS core
  SOURCES ${_oa_audioio_sources}
  TEST_SOURCES
    test/test_audioio.cpp
)

if(WIN32)
  target_link_libraries(oa_audioio PUBLIC ole32)
elseif(APPLE)
  find_library(OA_AUDIOTOOLBOX AudioToolbox REQUIRED)
  find_library(OA_COREAUDIO CoreAudio REQUIRED)
  find_library(OA_COREFOUNDATION CoreFoundation REQUIRED)
  target_link_libraries(oa_audioio PUBLIC
    ${OA_AUDIOTOOLBOX} ${OA_COREAUDIO} ${OA_COREFOUNDATION})
elseif(UNIX)
  target_link_libraries(oa_audioio PUBLIC dl)
endif()
