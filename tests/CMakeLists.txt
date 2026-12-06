# Cross-module integration tests (unit tests remain under modules/*/test).

set(OA_TESTDATA_DIR "${CMAKE_SOURCE_DIR}/testdata")

function(oa_add_integration_test name)
  cmake_parse_arguments(IT "" "" "SOURCES;LIBS" ${ARGN})
  add_executable(oa_itest_${name} ${IT_SOURCES})
  target_link_libraries(oa_itest_${name} PRIVATE ${IT_LIBS})
  target_include_directories(oa_itest_${name} PRIVATE
    ${CMAKE_BINARY_DIR}/include
    ${CMAKE_SOURCE_DIR}/tests
  )
  target_compile_features(oa_itest_${name} PRIVATE cxx_std_17)
  target_compile_definitions(oa_itest_${name} PRIVATE
    OA_TESTDATA_DIR="${OA_TESTDATA_DIR}"
  )
  add_test(NAME oa_itest_${name} COMMAND oa_itest_${name})
endfunction()

if(BUILD_oa_audiocodecs AND BUILD_oa_features)
  oa_add_integration_test(wav_mel
    SOURCES integration/test_wav_mel.cpp
    LIBS oa_features oa_audiocodecs oa_dsp oa_core
  )
endif()

if(BUILD_oa_audiocodecs AND BUILD_oa_features AND BUILD_oa_analysis)
  oa_add_integration_test(wav_analysis
    SOURCES integration/test_wav_analysis.cpp
    LIBS oa_analysis oa_features oa_audiocodecs oa_dsp oa_core
  )
endif()
