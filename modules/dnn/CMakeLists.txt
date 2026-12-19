oa_add_module(dnn
  DEPENDS core
  SOURCES
    src/dnn.cpp
    src/bundle.cpp
)

if(WITH_ONNXRUNTIME)
  if(NOT ONNXRUNTIME_ROOT)
    message(FATAL_ERROR
      "WITH_ONNXRUNTIME=ON requires ONNXRUNTIME_ROOT=<extracted onnxruntime release>")
  endif()
  target_sources(oa_dnn PRIVATE src/ort_backend.cpp)
  target_compile_definitions(oa_dnn PRIVATE OA_WITH_ONNXRUNTIME=1)
  target_include_directories(oa_dnn PRIVATE "${ONNXRUNTIME_ROOT}/include")
  target_link_directories(oa_dnn PUBLIC "${ONNXRUNTIME_ROOT}/lib")
  target_link_libraries(oa_dnn PRIVATE onnxruntime)
endif()
