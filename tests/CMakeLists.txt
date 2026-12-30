# All automated tests live under tests/ (unit + integration).

set(OA_TESTDATA_DIR "${PROJECT_SOURCE_DIR}/samples/testdata")

function(oa_add_test name)
  cmake_parse_arguments(T "" "PREFIX" "SOURCES;LIBS" ${ARGN})
  if(NOT T_PREFIX)
    set(T_PREFIX oa_test)
  endif()
  set(_exe ${T_PREFIX}_${name})
  add_executable(${_exe} ${T_SOURCES})
  target_link_libraries(${_exe} PRIVATE ${T_LIBS})
  target_include_directories(${_exe} PRIVATE
    ${PROJECT_BINARY_DIR}/include
    ${PROJECT_SOURCE_DIR}/tests
  )
  target_compile_features(${_exe} PRIVATE cxx_std_17)
  target_compile_definitions(${_exe} PRIVATE
    OA_TESTDATA_DIR="${OA_TESTDATA_DIR}"
  )
  # Shared-library runtime deployment: the Windows loader only searches the
  # EXE's own directory (and PATH) for DLLs, but module DLLs land in
  # build/modules/<m>/<Config>/. A missing DLL pops the 0xc0000135 error
  # dialog, which a non-interactive runner cannot dismiss — ctest hangs
  # until timeout with zero output (the "Windows, shared" leg: 12/12 tests,
  # runs 52260701299/52276290767). The oa_test_capi point fix further down
  # predates this general case and misses transitive module DLLs (oa_capi.dll
  # -> oa_features.dll ...), which is why oa_test_capi kept timing out too.
  # Copy every enabled shared module DLL next to each test EXE — the full
  # transitive set, since any module DLL may appear in an EXE's dependency
  # graph. ($<TARGET_RUNTIME_DLLS> would be exact but expands to nothing
  # outside Windows DLL builds — measured empty on Linux, CMake 3.22.)
  # Over-copying is harmless (copy_if_different, tiny files); Linux keeps
  # using its build-tree RPATH and ignores the copies. Static builds skip
  # the block entirely (no shared DLLs exist to deploy).
  if(BUILD_SHARED_LIBS)
    set(_oa_shared_dlls "")
    foreach(_m ${OA_ENABLED_MODULES})
      if(TARGET oa_${_m})
        get_target_property(_oa_m_type oa_${_m} TYPE)
        if(_oa_m_type STREQUAL "SHARED_LIBRARY")
          list(APPEND _oa_shared_dlls $<TARGET_FILE:oa_${_m}>)
        endif()
      endif()
    endforeach()
    if(_oa_shared_dlls)
      add_custom_command(TARGET ${_exe} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${_oa_shared_dlls} $<TARGET_FILE_DIR:${_exe}>
        COMMENT "Deploy runtime DLLs next to ${_exe}")
    endif()
  endif()
  add_test(NAME ${_exe} COMMAND ${_exe})
endfunction()

# --- unit ---
if(BUILD_oa_core)
  oa_add_test(core SOURCES unit/test_core.cpp LIBS oa_core)
endif()

# test_dsp links oa_analysis/oa_features and includes oa/analysis/analysis.hpp
# (the pitch-shift / time-stretch checks use oa::analysis::pitchF0), so it is
# gated on the same set as the golden test below — otherwise a build list with
# dsp but without analysis/features fails to configure.
if(BUILD_oa_dsp AND BUILD_oa_features AND BUILD_oa_analysis)
  oa_add_test(dsp SOURCES unit/test_dsp.cpp LIBS oa_analysis oa_features oa_dsp oa_core)
endif()

if(BUILD_oa_audiocodecs)
  oa_add_test(audiocodecs SOURCES unit/test_audiocodecs.cpp LIBS oa_audiocodecs oa_core)
  # SPRINT-013 (TASK-361): ChunkedReader streaming decode — chunk boundaries,
  # hostile truncation, streaming-vs-whole-buffer numerical identity, and the
  # >1 GiB proof (a real 60-minute WAV streams in constant memory while the
  # whole-buffer path rejects it on the frozen 1 GiB cap).
  oa_add_test(codec_stream SOURCES unit/test_codec_stream.cpp LIBS oa_audiocodecs oa_core)
  # TASK-353 (SPRINT-010): the decode-cap arithmetic test reaches into the
  # module-private codecs_internal.hpp the same way the asr/moonshine suites
  # reach into modules/asr/src.
  target_include_directories(oa_test_audiocodecs PRIVATE "${PROJECT_SOURCE_DIR}/modules/audiocodecs/src")
endif()

if(BUILD_oa_audioio)
  oa_add_test(audioio SOURCES unit/test_audioio.cpp LIBS oa_audioio oa_core)
endif()

if(BUILD_oa_features)
  oa_add_test(features SOURCES unit/test_features.cpp LIBS oa_features oa_dsp oa_core)
endif()

# Golden numerical baselines (stft/mel/pitch) — see tests/unit/gen_golden.py.
if(BUILD_oa_dsp AND BUILD_oa_features AND BUILD_oa_analysis)
  oa_add_test(golden SOURCES unit/test_golden.cpp LIBS oa_analysis oa_features oa_dsp oa_core)
endif()

if(BUILD_oa_highgui)
  oa_add_test(highgui SOURCES unit/test_highgui.cpp LIBS oa_highgui oa_features oa_dsp oa_audioio oa_core)
endif()

if(BUILD_oa_annotation)
  oa_add_test(annotation SOURCES unit/test_annotation.cpp LIBS oa_annotation oa_core)
  oa_add_test(annotation_json SOURCES unit/test_annotation_json.cpp LIBS oa_annotation oa_core)
  oa_add_test(annotation_textgrid SOURCES unit/test_annotation_textgrid.cpp LIBS oa_annotation oa_core)
  oa_add_test(annotation_nist SOURCES unit/test_annotation_nist.cpp LIBS oa_annotation oa_core)
endif()

# TASK-239 (SPRINT-17): deterministic random-feed guardrail across the
# JSON / TextGrid / WAV parse surfaces (review-2026-12.md P2).
if(BUILD_oa_annotation AND BUILD_oa_audiocodecs)
  oa_add_test(fuzz_parsers SOURCES unit/test_fuzz_parsers.cpp
    LIBS oa_annotation oa_audiocodecs oa_core)
endif()

if(BUILD_oa_gui)
  oa_add_test(gui SOURCES unit/test_gui.cpp LIBS oa_gui oa_core)
  oa_add_test(gui_annotation_editor SOURCES unit/test_gui_annotation_editor.cpp
    LIBS oa_gui oa_annotation oa_core)
  oa_add_test(gui_x11 SOURCES unit/test_gui_x11.cpp LIBS oa_gui oa_core)
endif()

if(BUILD_oa_analysis)
  oa_add_test(analysis SOURCES unit/test_analysis.cpp LIBS oa_analysis oa_dnn oa_audiocodecs oa_features oa_dsp oa_core)
endif()

if(BUILD_oa_capi)
  oa_add_test(capi SOURCES unit/test_capi.c LIBS oa_capi)
  # Ensure C++ runtime is linked when the test TU is pure C.
  set_target_properties(oa_test_capi PROPERTIES LINKER_LANGUAGE CXX)
  # Windows: oa_capi builds into modules/capi/Release while the test exe
  # lands in tests/Release, so the loader cannot find oa_capi.dll and the
  # implicit-import failure pops a hard-error dialog the runner cannot see
  # (ctest just times out with zero output). Copy the DLL next to the exe.
  if(WIN32 AND OPENAUDIO_CAPI_SHARED AND TARGET oa_capi)
    add_custom_command(TARGET oa_test_capi POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
              $<TARGET_FILE:oa_capi> $<TARGET_FILE_DIR:oa_test_capi>)
  endif()
endif()

if(BUILD_oa_dnn)
  oa_add_test(dnn SOURCES unit/test_dnn.cpp LIBS oa_dnn)
  if(WITH_ONNXRUNTIME)
    target_compile_definitions(oa_test_dnn PRIVATE OA_WITH_ONNXRUNTIME=1)
    # oa_dnn keeps onnxruntime PRIVATE; the link directory does not propagate
    # to consumers, so the test carries it too.
    target_link_directories(oa_test_dnn PRIVATE "${ONNXRUNTIME_ROOT}/lib")
  endif()
endif()

if(BUILD_oa_tts)
  oa_add_test(tts SOURCES unit/test_tts.cpp LIBS oa_tts)
endif()
if(BUILD_oa_generation)
  oa_add_test(generation SOURCES unit/test_generation.cpp LIBS oa_generation)
endif()
if(BUILD_oa_asr)
  oa_add_test(asr SOURCES unit/test_asr.cpp LIBS oa_asr oa_analysis oa_dnn oa_dsp oa_audiocodecs oa_features oa_core)
  oa_add_test(moonshine SOURCES unit/test_moonshine.cpp LIBS oa_asr oa_dnn)
  target_include_directories(oa_test_moonshine PRIVATE "${PROJECT_SOURCE_DIR}/modules/asr/src")
  # TASK-351 interop golden: the asr test reaches into the module-private
  # kaldi_fbank.h the same way the moonshine suite does.
  target_include_directories(oa_test_asr PRIVATE "${PROJECT_SOURCE_DIR}/modules/asr/src")
  if(WITH_ONNXRUNTIME)
    target_compile_definitions(oa_test_asr PRIVATE OA_WITH_ONNXRUNTIME=1)
    target_link_directories(oa_test_asr PRIVATE "${ONNXRUNTIME_ROOT}/lib")
  endif()
endif()

if(BUILD_oa_opencv_bridge)
  oa_add_test(opencv_bridge SOURCES unit/test_opencv_bridge.cpp LIBS oa_opencv_bridge oa_core)
endif()

# --- integration ---
if(BUILD_oa_audiocodecs AND BUILD_oa_features)
  oa_add_test(wav_mel
    PREFIX oa_itest
    SOURCES integration/test_wav_mel.cpp
    LIBS oa_features oa_audiocodecs oa_dsp oa_core
  )
endif()

if(BUILD_oa_audiocodecs AND BUILD_oa_features AND BUILD_oa_analysis)
  oa_add_test(wav_analysis
    PREFIX oa_itest
    SOURCES integration/test_wav_analysis.cpp
    LIBS oa_analysis oa_features oa_audiocodecs oa_dsp oa_core
  )
endif()

# Real-music time-scale modification (goldberg aria) — SPRINT-01.
if(BUILD_oa_audiocodecs AND BUILD_oa_dsp)
  oa_add_test(wav_tsm
    PREFIX oa_itest
    SOURCES integration/test_wav_tsm.cpp
    LIBS oa_dsp oa_audiocodecs oa_core
  )
endif()

# --- testdata integrity ---
# SHA256SUMS pins the shared CC0 fixtures, but nothing verified it, so a
# silently modified fixture would have drifted golden tests / sample output
# while looking like a code change (review-2026-12.md S-10). Needs no build
# artifacts; runs wherever coreutils sha256sum exists (skipped elsewhere).
find_program(OA_SHA256SUM_EXE sha256sum)
if(OA_SHA256SUM_EXE)
  add_test(NAME oa_test_testdata_sha256
    COMMAND ${OA_SHA256SUM_EXE} -c samples/testdata/SHA256SUMS
    WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
  # The fuzz corpus is pinned the same way (docs/testing.md): a silently
  # modified seed would drift the regression set while looking intentional.
  # Its SHA256SUMS paths are relative to the corpus dir, so run there.
  add_test(NAME oa_test_fuzz_corpus_sha256
    COMMAND ${OA_SHA256SUM_EXE} -c SHA256SUMS
    WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/tests/fuzz/corpus)
endif()

# --- fuzz (libFuzzer SPIKE, adopted plan B) ---
# The replay driver runs on every toolchain and feeds the shared corpus
# (seeds + historical crash regressions) through the same feed functions
# the libFuzzer engine uses; the engine targets themselves are clang-only
# and gated behind BUILD_OA_FUZZ.
if(BUILD_oa_annotation AND BUILD_oa_audiocodecs)
  oa_add_test(fuzz_replay
    SOURCES fuzz/fuzz_replay.cpp
    LIBS oa_annotation oa_audiocodecs oa_core)
  target_compile_definitions(oa_test_fuzz_replay PRIVATE
    OA_FUZZ_CORPUS_DIR="${PROJECT_SOURCE_DIR}/tests/fuzz/corpus"
  )
endif()

if(BUILD_oa_audiocodecs)
  # TASK-353 (SPRINT-010): resident OOM regression driver. Plain main on
  # every toolchain (the fuzz_replay pattern); it only needs the decode
  # path, not the annotation feeds, so it is not gated on BUILD_oa_annotation.
  oa_add_test(oom_repro
    SOURCES fuzz/oom_repro.cpp
    LIBS oa_audiocodecs oa_core)
  target_compile_definitions(oa_test_oom_repro PRIVATE
    OA_FUZZ_CORPUS_DIR="${PROJECT_SOURCE_DIR}/tests/fuzz/corpus"
  )
endif()

if(BUILD_OA_FUZZ)
  if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    message(WARNING
      "BUILD_OA_FUZZ=ON requires clang (libFuzzer lives in the clang "
      "runtime); engine targets are skipped for this toolchain.")
  elseif(NOT (BUILD_oa_annotation AND BUILD_oa_audiocodecs))
    message(WARNING
      "BUILD_OA_FUZZ=ON needs OPENAUDIO_BUILD_LIST to include annotation "
      "and audiocodecs; engine targets are skipped for this build list.")
  else()
    foreach(_surface wav mp3 ogg opus flac json textgrid ctm rttm)
      add_executable(fuzz_${_surface} fuzz/fuzz_${_surface}.cpp)
      target_compile_options(fuzz_${_surface} PRIVATE -fsanitize=fuzzer)
      target_link_options(fuzz_${_surface} PRIVATE -fsanitize=fuzzer)
      target_link_libraries(fuzz_${_surface} PRIVATE
        oa_annotation oa_audiocodecs oa_core)
      target_include_directories(fuzz_${_surface} PRIVATE
        ${PROJECT_SOURCE_DIR}/tests
        ${PROJECT_BINARY_DIR}/include
      )
      target_compile_features(fuzz_${_surface} PRIVATE cxx_std_17)
    endforeach()
  endif()
endif()
