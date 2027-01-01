# Does a build tree run ninja through the shared job limit, and only where it
# should?
#
# Run with `cmake -P`. Source-only: it calls the kit's macro with the variables
# a configure would have, over a synthesized root, so it needs no compiler.

cmake_minimum_required(VERSION 3.25)

if(NOT CMAKE_HOST_APPLE)
  message(STATUS "skipped: the shared job limit is macOS only")
  return()
endif()

get_filename_component(_kit "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(NOT SCADA_TEST_SCRATCH_DIR)
  set(SCADA_TEST_SCRATCH_DIR "${CMAKE_CURRENT_BINARY_DIR}/job-pool-test")
endif()
file(REMOVE_RECURSE "${SCADA_TEST_SCRATCH_DIR}")
include("${_kit}/ScadaLocal.cmake")

# One configure: what CMAKE_MAKE_PROGRAM ends up as. The pool here answers
# `install` with `installed`, as the real one does, or with nothing when the
# ninja is too old.
function(expect_make_program what installed generator tree_file before want)
  set(SCADA_PRODUCT_SEARCH_ROOT "${SCADA_TEST_SCRATCH_DIR}/${what}")
  file(WRITE "${SCADA_PRODUCT_SEARCH_ROOT}/tools/build/job_pool.py"
    "import sys\n"
    "print({'install': '${installed}', 'real-ninja': '/real/ninja'}[sys.argv[1]])\n")
  if(tree_file)
    file(WRITE "${SCADA_PRODUCT_SEARCH_ROOT}/.scada-tree" "")
  endif()
  set(CMAKE_GENERATOR "${generator}")
  set(CMAKE_MAKE_PROGRAM "${before}" CACHE FILEPATH "" FORCE)
  scada_use_job_pool()
  if("${CMAKE_MAKE_PROGRAM}" STREQUAL "${want}")
    message(STATUS "ok: ${what}")
  else()
    message(SEND_ERROR "${what}: '${CMAKE_MAKE_PROGRAM}', not '${want}'")
  endif()
endfunction()

set(_multi "Ninja Multi-Config")
set(_pool "/home/pool-bin/ninja")
expect_make_program(new-tree "${_pool}" "${_multi}" TRUE "" "${_pool}")
expect_make_program(configured-tree "${_pool}" "${_multi}" TRUE "/x/ninja" "${_pool}")
expect_make_program(old-ninja "" "${_multi}" TRUE "/x/ninja" "/x/ninja")
expect_make_program(export "${_pool}" "${_multi}" FALSE "/x/ninja" "/x/ninja")
expect_make_program(makefiles "${_pool}" "Unix Makefiles" TRUE "/x/make" "/x/make")
set(SCADA_JOB_POOL OFF)
expect_make_program(off-before "${_pool}" "${_multi}" TRUE "/x/ninja" "/x/ninja")
expect_make_program(off-after "${_pool}" "${_multi}" TRUE "${_pool}" "/real/ninja")
expect_make_program(off-new-tree "${_pool}" "${_multi}" TRUE "" "/real/ninja")
