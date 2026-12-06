# Resolve OPENAUDIO_BUILD_LIST → BUILD_oa_* and pull dependencies.

function(oa_list_contains list_var item out_var)
  set(_found FALSE)
  foreach(_x ${${list_var}})
    if(_x STREQUAL "${item}")
      set(_found TRUE)
    endif()
  endforeach()
  set(${out_var} ${_found} PARENT_SCOPE)
endfunction()

function(oa_expand_build_list)
  string(REPLACE " " "" _raw "${OPENAUDIO_BUILD_LIST}")
  string(REPLACE "," ";" _requested "${_raw}")

  set(_enabled core)
  foreach(m ${_requested})
    if(NOT m STREQUAL "")
      list(APPEND _enabled ${m})
    endif()
  endforeach()
  list(REMOVE_DUPLICATES _enabled)

  # Expand dependencies until fixed point
  set(_changed TRUE)
  while(_changed)
    set(_changed FALSE)
    set(_copy ${_enabled})
    foreach(m ${_copy})
      if(DEFINED OA_DEPS_${m})
        foreach(d ${OA_DEPS_${m}})
          oa_list_contains(_enabled ${d} _has)
          if(NOT _has)
            list(APPEND _enabled ${d})
            set(_changed TRUE)
          endif()
        endforeach()
      endif()
    endforeach()
    list(REMOVE_DUPLICATES _enabled)
  endwhile()

  foreach(m ${OA_ALL_MODULES})
    oa_list_contains(_enabled ${m} _on)
    if(_on)
      set(BUILD_oa_${m} ON CACHE BOOL "Build oa_${m}" FORCE)
    else()
      if(m STREQUAL "core")
        set(BUILD_oa_core ON CACHE BOOL "Build oa_core" FORCE)
      else()
        set(BUILD_oa_${m} OFF CACHE BOOL "Build oa_${m}" FORCE)
      endif()
    endif()
  endforeach()

  set(OA_ENABLED_MODULES ${_enabled} PARENT_SCOPE)
  message(STATUS "OpenAudio enabled modules: ${_enabled}")
endfunction()

# oa_add_module(name DEPENDS dep1 dep2 SOURCES ... HEADERS ...)
function(oa_add_module name)
  cmake_parse_arguments(OA_MOD "" "" "DEPENDS;SOURCES;HEADERS;TEST_SOURCES" ${ARGN})

  set(_target oa_${name})
  set(_mod_dir ${CMAKE_SOURCE_DIR}/modules/${name})

  add_library(${_target} ${OA_MOD_SOURCES})
  add_library(OpenAudio::${name} ALIAS ${_target})

  target_include_directories(${_target}
    PUBLIC
      $<BUILD_INTERFACE:${_mod_dir}/include>
      $<INSTALL_INTERFACE:include>
    PRIVATE
      ${CMAKE_SOURCE_DIR}/3rdparty
  )

  target_compile_features(${_target} PUBLIC cxx_std_17)
  target_compile_definitions(${_target} PUBLIC OA_HAVE_MODULE_${name}=1)

  foreach(dep ${OA_MOD_DEPENDS})
    if(TARGET oa_${dep})
      target_link_libraries(${_target} PUBLIC oa_${dep})
    endif()
  endforeach()

  set_target_properties(${_target} PROPERTIES
    OUTPUT_NAME "oa_${name}"
    EXPORT_NAME ${name}
  )

  if(BUILD_OA_TESTS AND OA_MOD_TEST_SOURCES)
    add_executable(oa_test_${name} ${OA_MOD_TEST_SOURCES})
    target_link_libraries(oa_test_${name} PRIVATE ${_target})
    target_compile_features(oa_test_${name} PRIVATE cxx_std_17)
    add_test(NAME oa_test_${name} COMMAND oa_test_${name})
  endif()
endfunction()

function(oa_generate_umbrella_header)
  set(_path ${CMAKE_BINARY_DIR}/include/oa/oa.hpp)
  file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/include/oa)
  set(_content "// Auto-generated umbrella header — only enabled modules\n#pragma once\n\n")
  string(APPEND _content "#include <oa/core/core.hpp>\n")
  foreach(m ${OA_ENABLED_MODULES})
    if(NOT m STREQUAL "core")
      if(EXISTS ${CMAKE_SOURCE_DIR}/modules/${m}/include/oa/${m}/${m}.hpp)
        string(APPEND _content "#include <oa/${m}/${m}.hpp>\n")
      endif()
    endif()
  endforeach()
  file(WRITE ${_path} "${_content}")
endfunction()
