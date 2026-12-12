# Shared by default so language bindings (ctypes) can LoadLibrary liboa_capi.so.
set(_oa_capi_type STATIC)
if(OPENAUDIO_CAPI_SHARED OR BUILD_SHARED_LIBS)
  set(_oa_capi_type SHARED)
endif()

set(_oa_capi_srcs
  src/oa_status.cpp
  src/oa_audio.cpp
  src/oa_codecs.cpp
  src/oa_dsp.cpp
  src/oa_features.cpp
  src/oa_analysis.cpp
  src/oa_ops.cpp
)

add_library(oa_capi ${_oa_capi_type} ${_oa_capi_srcs})
add_library(OpenAudio::capi ALIAS oa_capi)

target_include_directories(oa_capi
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${PROJECT_BINARY_DIR}/include>
    $<INSTALL_INTERFACE:include>
  PRIVATE
    ${PROJECT_SOURCE_DIR}/3rdparty
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_features(oa_capi PUBLIC cxx_std_17)
target_compile_definitions(oa_capi PUBLIC OA_HAVE_MODULE_capi=1)

# Static deps must be PIC when linked into a shared liboa_capi.
foreach(_dep oa_core oa_dsp oa_audiocodecs oa_features oa_analysis)
  if(TARGET ${_dep})
    set_property(TARGET ${_dep} PROPERTY POSITION_INDEPENDENT_CODE ON)
    target_link_libraries(oa_capi PUBLIC ${_dep})
  endif()
endforeach()

set_target_properties(oa_capi PROPERTIES
  OUTPUT_NAME "oa_capi"
  EXPORT_NAME capi
  POSITION_INDEPENDENT_CODE ON
)

if(_oa_capi_type STREQUAL "SHARED")
  target_compile_definitions(oa_capi PRIVATE OA_CAPI_EXPORTS)
  if(UNIX AND NOT APPLE)
    # Prefer RPATH relative to the loader for local/dev shared use.
    set_target_properties(oa_capi PROPERTIES
      BUILD_RPATH "\$ORIGIN"
      INSTALL_RPATH "\$ORIGIN"
    )
  endif()
endif()
