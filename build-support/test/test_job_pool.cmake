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

# One configure: what CMAKE_MAKE_PROGRAM ends up as.
function(expect_make_program what version generator tree_file before want)
  set(SCADA_PRODUCT_SEARCH_ROOT "${SCADA_TEST_SCRATCH_DIR}/${what}")
  set(_ninja "${SCADA_PRODUCT_SEARCH_ROOT}/tools/build/pool-bin/ninja")
  file(WRITE "${_ninja}" "#!/bin/sh\necho ${version}\n")
  file(CHMOD "${_ninja}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
  if(tree_file)
    file(WRITE "${SCADA_PRODUCT_SEARCH_ROOT}/.scada-tree" "")
  endif()
  set(CMAKE_GENERATOR "${generator}")
  string(REPLACE "<pool>" "${_ninja}" before "${before}")
  string(REPLACE "<pool>" "${_ninja}" want "${want}")
  set(CMAKE_MAKE_PROGRAM "${before}" CACHE FILEPATH "" FORCE)
  scada_use_job_pool()
  if("${CMAKE_MAKE_PROGRAM}" STREQUAL "${want}")
    message(STATUS "ok: ${what}")
  else()
    message(SEND_ERROR "${what}: '${CMAKE_MAKE_PROGRAM}', not '${want}'")
  endif()
endfunction()

set(_multi "Ninja Multi-Config")
expect_make_program(new-tree 1.13.2 "${_multi}" TRUE "" "<pool>")
expect_make_program(configured-tree 1.13.2 "${_multi}" TRUE "/x/ninja" "<pool>")
expect_make_program(old-ninja 1.12.1 "${_multi}" TRUE "/x/ninja" "/x/ninja")
expect_make_program(export 1.13.2 "${_multi}" FALSE "/x/ninja" "/x/ninja")
expect_make_program(makefiles 1.13.2 "Unix Makefiles" TRUE "/x/make" "/x/make")
set(SCADA_JOB_POOL OFF)
expect_make_program(off-before 1.13.2 "${_multi}" TRUE "/x/ninja" "/x/ninja")
expect_make_program(off-after 1.13.2 "${_multi}" TRUE "<pool>" "")
