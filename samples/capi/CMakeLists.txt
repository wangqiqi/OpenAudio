oa_add_sample(hello_c
  GROUP capi
  REQUIRES capi
  SOURCES hello_c.c
  LIBS oa_capi
)

if(TARGET oa_sample_hello_c)
  set_target_properties(oa_sample_hello_c PROPERTIES LINKER_LANGUAGE CXX)
endif()

oa_add_sample(hello_dsp
  GROUP capi
  REQUIRES capi
  SOURCES hello_dsp.c
  LIBS oa_capi
)

if(TARGET oa_sample_hello_dsp)
  set_target_properties(oa_sample_hello_dsp PROPERTIES LINKER_LANGUAGE CXX)
endif()
