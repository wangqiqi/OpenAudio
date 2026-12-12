oa_add_sample(play_tone
  GROUP audioio
  REQUIRES audioio core
  SOURCES play_tone.cpp
  LIBS oa_audioio oa_core
)

oa_add_sample(capture_playback
  GROUP audioio
  REQUIRES audioio core
  SOURCES capture_playback.cpp
  LIBS oa_audioio oa_core
)
