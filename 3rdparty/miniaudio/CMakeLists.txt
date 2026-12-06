add_library(oa_miniaudio STATIC miniaudio_impl.cpp)
add_library(OpenAudio::miniaudio ALIAS oa_miniaudio)

target_include_directories(oa_miniaudio PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/..
)

# Linux/Unix system deps used by miniaudio
if(UNIX AND NOT APPLE)
  find_package(Threads REQUIRED)
  target_link_libraries(oa_miniaudio PUBLIC Threads::Threads dl m)
elseif(APPLE)
  find_library(COREAUDIO_LIBRARY CoreAudio)
  find_library(AUDIOUNIT_LIBRARY AudioUnit)
  find_library(AUDIOTOOLBOX_LIBRARY AudioToolbox)
  target_link_libraries(oa_miniaudio PUBLIC
    ${COREAUDIO_LIBRARY} ${AUDIOUNIT_LIBRARY} ${AUDIOTOOLBOX_LIBRARY})
endif()

target_compile_definitions(oa_miniaudio PUBLIC OA_WITH_MINIAUDIO=1)
