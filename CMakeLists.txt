cmake_minimum_required(VERSION 3.16)
project(OpenAudio VERSION 1.10.1 LANGUAGES C CXX)

include(CTest)
include(${PROJECT_SOURCE_DIR}/cmake/OpenAudioOptions.cmake)
include(${PROJECT_SOURCE_DIR}/cmake/OpenAudioModule.cmake)

oa_expand_build_list()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Default to an optimized build when the user did not pick a type
# (a bare `cmake -S . -B build` used to produce an unoptimized -O0 tree).
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING
      "Build type (Debug/Release/RelWithDebInfo/MinSizeRel)" FORCE)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-Wall -Wextra)
endif()

# --- modules (order: deps first) ---
add_subdirectory(modules/core)

# dnn precedes every task module that links it (analysis depends on dnn
# since the neural VAD; oa_add_module links deps via if(TARGET), which
# silently skips targets that do not exist yet).
if(BUILD_oa_dnn)
  add_subdirectory(modules/dnn)
endif()
if(BUILD_oa_dsp)
  add_subdirectory(modules/dsp)
endif()
if(BUILD_oa_audiocodecs)
  add_subdirectory(modules/audiocodecs)
endif()
if(BUILD_oa_audioio)
  add_subdirectory(modules/audioio)
endif()
if(BUILD_oa_features)
  add_subdirectory(modules/features)
endif()
if(BUILD_oa_analysis)
  add_subdirectory(modules/analysis)
endif()
if(BUILD_oa_asr)
  add_subdirectory(modules/asr)
endif()
if(BUILD_oa_tts)
  add_subdirectory(modules/tts)
endif()
if(BUILD_oa_generation)
  add_subdirectory(modules/generation)
endif()
if(BUILD_oa_highgui)
  add_subdirectory(modules/highgui)
endif()
if(BUILD_oa_annotation)
  add_subdirectory(modules/annotation)
endif()
if(BUILD_oa_gui)
  add_subdirectory(modules/gui)
endif()
if(BUILD_oa_capi)
  add_subdirectory(modules/capi)
endif()
if(BUILD_oa_opencv_bridge)
  if(NOT WITH_OPENCV)
    message(FATAL_ERROR "opencv_bridge is in BUILD_LIST but WITH_OPENCV=OFF — enable -DWITH_OPENCV=ON")
  endif()
  add_subdirectory(modules/opencv_bridge)
endif()

oa_generate_umbrella_header()

# Expose generated umbrella + all module includes to consumers via INTERFACE
add_library(openaudio_interface INTERFACE)
target_include_directories(openaudio_interface INTERFACE
  $<BUILD_INTERFACE:${PROJECT_BINARY_DIR}/include>
  $<INSTALL_INTERFACE:include>
)
foreach(m ${OA_ENABLED_MODULES})
  if(TARGET oa_${m})
    target_link_libraries(openaudio_interface INTERFACE oa_${m})
  endif()
endforeach()
add_library(OpenAudio::OpenAudio ALIAS openaudio_interface)

if(BUILD_oa_world)
  # Collect sources from enabled module targets is non-trivial; for v0.1 link an INTERFACE
  # named world that pulls all enabled libs (true amalgamation can come later).
  add_library(openaudio_world INTERFACE)
  foreach(m ${OA_ENABLED_MODULES})
    if(TARGET oa_${m})
      target_link_libraries(openaudio_world INTERFACE oa_${m})
    endif()
  endforeach()
  target_include_directories(openaudio_world INTERFACE
    $<BUILD_INTERFACE:${PROJECT_BINARY_DIR}/include>
    $<INSTALL_INTERFACE:include>
  )
  add_library(OpenAudio::world ALIAS openaudio_world)
endif()

# --- install / export: enables find_package(OpenAudio) downstream ---
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(OA_INSTALL_TARGETS openaudio_interface)
set_target_properties(openaudio_interface PROPERTIES EXPORT_NAME OpenAudio)
if(BUILD_oa_world)
  list(APPEND OA_INSTALL_TARGETS openaudio_world)
  set_target_properties(openaudio_world PROPERTIES EXPORT_NAME world)
endif()
foreach(m ${OA_ENABLED_MODULES})
  if(TARGET oa_${m})
    list(APPEND OA_INSTALL_TARGETS oa_${m})
    install(DIRECTORY ${PROJECT_SOURCE_DIR}/modules/${m}/include/oa/
            DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/oa
            FILES_MATCHING PATTERN "*.hpp" PATTERN "*.h")
  endif()
endforeach()

install(TARGETS ${OA_INSTALL_TARGETS} EXPORT OpenAudioTargets
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
  INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)
install(FILES ${PROJECT_BINARY_DIR}/include/oa/oa.hpp
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/oa)
if(EXISTS ${PROJECT_BINARY_DIR}/include/oa/core/version.hpp)
  install(FILES ${PROJECT_BINARY_DIR}/include/oa/core/version.hpp
          DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/oa/core)
endif()
install(EXPORT OpenAudioTargets
  FILE OpenAudioTargets.cmake NAMESPACE OpenAudio::
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/OpenAudio
)
configure_package_config_file(
  ${PROJECT_SOURCE_DIR}/cmake/OpenAudioConfig.cmake.in
  ${PROJECT_BINARY_DIR}/cmake/OpenAudioConfig.cmake
  INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/OpenAudio
)
write_basic_package_version_file(
  ${PROJECT_BINARY_DIR}/cmake/OpenAudioConfigVersion.cmake
  VERSION ${PROJECT_VERSION}
  COMPATIBILITY SameMajorVersion
)
install(FILES
  ${PROJECT_BINARY_DIR}/cmake/OpenAudioConfig.cmake
  ${PROJECT_BINARY_DIR}/cmake/OpenAudioConfigVersion.cmake
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/OpenAudio
)

if(BUILD_OA_SAMPLES)
  add_subdirectory(samples)
endif()

if(BUILD_OA_BENCH)
  add_subdirectory(bench)
endif()

if(BUILD_OA_TESTS)
  add_subdirectory(tests)
endif()

message(STATUS "OpenAudio ${PROJECT_VERSION} configured")
