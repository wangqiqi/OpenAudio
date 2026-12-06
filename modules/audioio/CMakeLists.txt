oa_add_module(audioio
  DEPENDS core
  SOURCES
    src/alsa_dyn.cpp
    src/audioio_alsa.cpp
  TEST_SOURCES
    test/test_audioio.cpp
)

if(UNIX AND NOT APPLE)
  target_link_libraries(oa_audioio PUBLIC dl)
endif()
