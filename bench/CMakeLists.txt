# Performance harness executables (BUILD_OA_BENCH=ON).
# Not registered with ctest — run manually, e.g.:
#   ./build/bench/oa_bench_dsp

add_executable(oa_bench_dsp oa_bench_dsp.cpp)
target_link_libraries(oa_bench_dsp PRIVATE oa_analysis oa_features oa_audiocodecs oa_dsp oa_core)
target_include_directories(oa_bench_dsp PRIVATE ${PROJECT_BINARY_DIR}/include)
target_compile_features(oa_bench_dsp PRIVATE cxx_std_17)
target_compile_definitions(oa_bench_dsp PRIVATE
  OA_TESTDATA_DIR="${PROJECT_SOURCE_DIR}/samples/testdata"
)
