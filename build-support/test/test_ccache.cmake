# When does `scada_product_prologue()` send the compiles through ccache?
#
# Run with `cmake -P`. Source-only: it runs the real prologue on a copy of the
# kit, with a stand-in for ccache, so it needs no compiler and no cache. Worth
# a test because a wrong answer does not fail a build: it is slow, or it takes
# a launcher away from whoever chose one. macOS only, as the feature is.

cmake_minimum_required(VERSION 3.20)

if(NOT CMAKE_HOST_APPLE)
  message(STATUS "skipped: macOS only")
  return()
endif()

get_filename_component(_kit "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(NOT SCADA_TEST_SCRATCH_DIR)
  set(SCADA_TEST_SCRATCH_DIR "${CMAKE_CURRENT_BINARY_DIR}/ccache-test")
endif()
file(REMOVE_RECURSE "${SCADA_TEST_SCRATCH_DIR}")

# A monorepo checkout and an export differ here only by `.scada-tree`.
foreach(_layout IN ITEMS monorepo export)
  set(_root "${SCADA_TEST_SCRATCH_DIR}/${_layout}")
  file(COPY "${_kit}/ScadaProducts.cmake" "${_kit}/ScadaProductBase.cmake"
            "${_kit}/ScadaLocal.cmake"
       DESTINATION "${_root}/build-support")
  file(WRITE "${_root}/case.cmake"
    "include(\"${_root}/build-support/ScadaProducts.cmake\")\n"
    "include(\"${_root}/build-support/ScadaProductBase.cmake\")\n"
    "scada_product_prologue()\n"
    "message(STATUS \"launcher=[\${CMAKE_CXX_COMPILER_LAUNCHER}] \"\n"
    "  \"c=[\${CMAKE_C_COMPILER_LAUNCHER}] \"\n"
    "  \"nopch=[\${CMAKE_DISABLE_PRECOMPILE_HEADERS}]\")\n")
endforeach()
file(WRITE "${SCADA_TEST_SCRATCH_DIR}/monorepo/.scada-tree" "")

set(CCACHE "${SCADA_TEST_SCRATCH_DIR}/bin/ccache")
file(WRITE "${CCACHE}" "#!/bin/sh\n")
file(CHMOD "${CCACHE}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)

# Runs the prologue in `layout` and fails unless its output has `expected`.
# ARGN: -D arguments, and NAME=value for the environment.
function(expect what layout expected)
  set(_defines "-DCMAKE_PROGRAM_PATH=${SCADA_TEST_SCRATCH_DIR}/bin")
  set(_environment --unset=CMAKE_C_COMPILER_LAUNCHER
    --unset=CMAKE_CXX_COMPILER_LAUNCHER --unset=SCADA_LOCAL_CONFIG)
  foreach(_arg IN LISTS ARGN)
    if(_arg MATCHES "^-D")
      list(APPEND _defines "${_arg}")
    else()
      list(APPEND _environment "${_arg}")
    endif()
  endforeach()
  execute_process(
    COMMAND ${CMAKE_COMMAND} -E env ${_environment}
      ${CMAKE_COMMAND} ${_defines}
      -P "${SCADA_TEST_SCRATCH_DIR}/${layout}/case.cmake"
    RESULT_VARIABLE _result OUTPUT_VARIABLE _output ERROR_VARIABLE _output)
  string(FIND "${_output}" "${expected}" _at)
  if(NOT _result EQUAL 0 OR _at EQUAL -1)
    message(FATAL_ERROR "${what}: expected '${expected}' in:\n${_output}")
  endif()
  message(STATUS "ok: ${what}")
endfunction()

set(NONE "launcher=[] c=[] nopch=[]")
set(_root "${SCADA_TEST_SCRATCH_DIR}/monorepo")
set(USED "${CCACHE};base_dir=${_root};hash_dir=true;absolute_paths_in_stderr=true")
expect("a new tree of the monorepo" monorepo
  "launcher=[${USED}] c=[${USED}] nopch=[ON]")
expect("an export" export "${NONE}")
expect("turned off" monorepo "${NONE}" -DSCADA_CCACHE=OFF)
expect("a tree that is configured already" monorepo "${NONE}"
  -DCMAKE_CXX_COMPILER=/usr/bin/c++)
expect("a launcher from the command line" monorepo
  "launcher=[mine] c=[] nopch=[]" -DCMAKE_CXX_COMPILER_LAUNCHER=mine)
expect("a launcher from the environment" monorepo "${NONE}"
  CMAKE_CXX_COMPILER_LAUNCHER=mine)
