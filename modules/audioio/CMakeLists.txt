set(_audioio_sources src/audioio_miniaudio.cpp)

oa_add_module(audioio
  DEPENDS core
  SOURCES ${_audioio_sources}
  TEST_SOURCES
    test/test_audioio.cpp
)

if(WITH_MINIAUDIO AND TARGET oa_miniaudio)
  target_link_libraries(oa_audioio PUBLIC oa_miniaudio)
  target_compile_definitions(oa_audioio PUBLIC OA_WITH_MINIAUDIO=1)
endif()
