# The first oa::gui application: waveform + annotations + transport.
# audioio is optional here — without it the sample still builds and runs
# (playback soft-skipped); with it, OA_SAMPLE_HAVE_AUDIOIO wires the
# best-effort device feed.
oa_add_sample(player
  GROUP gui
  REQUIRES gui audiocodecs core
  SOURCES audio_player.cpp
  LIBS oa_gui oa_audiocodecs oa_core
)
# Guard on TARGET too: oa_add_sample() skips the sample when its group
# (gui) or a required module is disabled, so the target may not exist.
if(BUILD_oa_audioio AND TARGET oa_sample_player)
  target_link_libraries(oa_sample_player PRIVATE oa_audioio)
  target_compile_definitions(oa_sample_player PRIVATE OA_SAMPLE_HAVE_AUDIOIO=1)
endif()