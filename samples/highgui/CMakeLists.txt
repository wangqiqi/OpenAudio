oa_add_sample(render_gallery
  GROUP highgui
  REQUIRES highgui features audiocodecs dsp core
  SOURCES render_gallery.cpp
  LIBS oa_highgui oa_features oa_audiocodecs oa_dsp oa_core
)

oa_add_sample(play_mel
  GROUP highgui
  REQUIRES highgui features audiocodecs audioio dsp core
  SOURCES play_mel.cpp
  LIBS oa_highgui oa_features oa_audiocodecs oa_dsp oa_audioio oa_core
)
