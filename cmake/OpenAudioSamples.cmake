# Sample selection (OpenCV-like on-demand examples).
#
# OPENAUDIO_SAMPLES_LIST:
#   - "all" (default): every sample whose required modules are enabled
#   - comma list of sample *groups*: core,dsp,audiocodecs,features,analysis,audioio,highgui,dnn,asr,gui,capi
#
# Individual samples can also be toggled with BUILD_oa_sample_<name>=ON/OFF after configure.

set(OPENAUDIO_SAMPLES_LIST "all"
  CACHE STRING "Sample groups to build: all or comma list (core,dsp,audiocodecs,features,analysis,audioio,highgui,dnn,asr,gui,capi)")

function(oa_sample_group_enabled group out_var)
  string(TOLOWER "${OPENAUDIO_SAMPLES_LIST}" _list)
  string(REPLACE " " "" _list "${_list}")
  if(_list STREQUAL "all" OR _list STREQUAL "")
    set(${out_var} TRUE PARENT_SCOPE)
    return()
  endif()
  string(REPLACE "," ";" _items "${_list}")
  set(_found FALSE)
  foreach(g ${_items})
    if(g STREQUAL "${group}")
      set(_found TRUE)
    endif()
  endforeach()
  set(${out_var} ${_found} PARENT_SCOPE)
endfunction()

# oa_add_sample(name GROUP group REQUIRES mod1 mod2 SOURCES ... [LIBS ...])
function(oa_add_sample name)
  cmake_parse_arguments(S "" "GROUP" "REQUIRES;SOURCES;LIBS" ${ARGN})

  oa_sample_group_enabled("${S_GROUP}" _group_on)
  if(NOT _group_on)
    return()
  endif()

  foreach(req ${S_REQUIRES})
    if(NOT BUILD_oa_${req})
      return()
    endif()
  endforeach()

  option(BUILD_oa_sample_${name} "Build sample ${name}" ON)
  if(NOT BUILD_oa_sample_${name})
    return()
  endif()

  set(_libs ${S_LIBS})
  if(NOT _libs)
    foreach(req ${S_REQUIRES})
      list(APPEND _libs oa_${req})
    endforeach()
  endif()

  add_executable(oa_sample_${name} ${S_SOURCES})
  target_link_libraries(oa_sample_${name} PRIVATE ${_libs})
  target_include_directories(oa_sample_${name} PRIVATE
    ${PROJECT_BINARY_DIR}/include
    ${PROJECT_SOURCE_DIR}/samples
  )
  target_compile_features(oa_sample_${name} PRIVATE cxx_std_17)
  target_compile_definitions(oa_sample_${name} PRIVATE
    OA_TESTDATA_DIR="${PROJECT_SOURCE_DIR}/samples/testdata"
  )
  set_target_properties(oa_sample_${name} PROPERTIES OUTPUT_NAME "${name}")
  message(STATUS "OpenAudio sample: ${name} (group=${S_GROUP})")
endfunction()
