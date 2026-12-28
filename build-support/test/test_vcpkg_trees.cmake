# Do build trees share one copy of the vcpkg libraries when SCADA_VCPKG_TREES
# is set, without being able to disturb each other?
#
# Run with `cmake -P`. Source-only: it calls the kit's own functions in the
# order a configure does, over a synthesized installed tree, so it needs no
# compiler, toolchain or vcpkg. `install()` below stands in for `vcpkg install`.
#
# The cases that matter most are the ones that must NOT reuse a tree: another
# library set, a tree that already has libraries, a store with a hole in it.

cmake_minimum_required(VERSION 3.25)

if(NOT CMAKE_HOST_APPLE)
  message(STATUS "skipped: stored vcpkg trees are macOS only")
  return()
endif()

get_filename_component(_kit "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(NOT SCADA_TEST_SCRATCH_DIR)
  set(SCADA_TEST_SCRATCH_DIR "${CMAKE_CURRENT_BINARY_DIR}/vcpkg-trees-test")
endif()
file(REMOVE_RECURSE "${SCADA_TEST_SCRATCH_DIR}")
include("${_kit}/ScadaLocal.cmake")

set(_root "${SCADA_TEST_SCRATCH_DIR}")
set(ENV{SCADA_VCPKG_TREES} "${_root}/trees")
set(ENV{VCPKG_ROOT} "${_root}/vcpkg")
set(SCADA_PRODUCT_SEARCH_ROOT "${_root}/src")
file(WRITE "${_root}/src/ports/p/portfile.cmake" "one")
foreach(_product IN ITEMS a b)
  file(WRITE "${_root}/src/${_product}/vcpkg.json"
    "{\"name\":\"${_product}\",\"dependencies\":[\"boost\",{\"name\":\"grpc\"}]}")
endforeach()
file(WRITE "${_root}/src/other/vcpkg.json"
  "{\"name\":\"other\",\"dependencies\":[\"boost\"]}")

macro(expect what condition)
  if(${condition})
    message(STATUS "ok: ${what}")
  else()
    set(SCADA_TEST_FAILED TRUE)
    message(SEND_ERROR "${what}")
  endif()
endmacro()

# What a configure of `product` in build tree `build` does before project().
macro(adopt product build)
  set(CMAKE_SOURCE_DIR "${_root}/src/${product}")
  set(CMAKE_BINARY_DIR "${_root}/build/${build}")
  file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}")
  set_property(GLOBAL PROPERTY SCADA_VCPKG_TREE_STORE "")
  scada_adopt_vcpkg_tree()
  set(_lib "${CMAKE_BINARY_DIR}/vcpkg_installed/t/lib/x.a")
  set(_adopted FALSE)
  if(EXISTS "${_lib}")
    set(_adopted TRUE)
  endif()
endmacro()

# Stands in for `vcpkg install`: package version `version`.
macro(install version)
  file(WRITE "${_lib}" "${version}")
  file(WRITE "${CMAKE_BINARY_DIR}/vcpkg_installed/vcpkg/status" "abi ${version}")
endmacro()

macro(expect_no_leftovers)
  file(GLOB_RECURSE _left LIST_DIRECTORIES TRUE "${_root}/*partial-*")
  # GLOB_RECURSE lists every directory it walks, whatever the pattern.
  list(FILTER _left INCLUDE REGEX "\\.partial-")
  set(_clean TRUE)
  if(_left)
    set(_clean FALSE)
  endif()
  expect("no partial copy is left behind (${_left})" _clean)
endmacro()

adopt(a a1)
expect("an empty store gives nothing" "NOT;_adopted")
install(1)
scada_store_vcpkg_tree()

adopt(a a2)
expect("a second tree of the same product starts with the libraries" _adopted)
adopt(b b1)
expect("so does another product with the same dependencies" _adopted)

# Writing to one clone reaches neither the store nor the other clones.
file(WRITE "${_lib}" "scribbled")
adopt(a a3)
file(READ "${_lib}" _content)
expect("clones are independent" "_content;STREQUAL;1")

adopt(other other1)
expect("another library set gets nothing" "NOT;_adopted")

file(WRITE "${_root}/src/ports/p/portfile.cmake" "two")
adopt(a ports)
expect("a changed overlay port gets nothing" "NOT;_adopted")
file(WRITE "${_root}/src/ports/p/portfile.cmake" "one")

# vcpkg found the clone out of date and reinstalled: the next tree starts from
# what it installed.
adopt(a a4)
install(2)
scada_store_vcpkg_tree()
adopt(a a5)
file(READ "${_lib}" _content)
expect("a newer set replaces the stored one" "_content;STREQUAL;2")

# A reconfigure keeps what the tree has, and does not store it.
install(3)
adopt(a a5)
scada_store_vcpkg_tree()
file(READ "${_lib}" _content)
expect("a reconfigure keeps its libraries" "_content;STREQUAL;3")
adopt(a a6)
file(READ "${_lib}" _content)
expect("a reconfigure stores nothing" "_content;STREQUAL;2")

# The stored tree was deleted under `current`: fall back, then heal.
file(GLOB _stores LIST_DIRECTORIES TRUE "${_root}/trees/*/*")
foreach(_dir IN LISTS _stores)
  if(IS_DIRECTORY "${_dir}")
    file(REMOVE_RECURSE "${_dir}")
  endif()
endforeach()
adopt(a a7)
expect("a deleted stored tree gives nothing" "NOT;_adopted")
install(2)
scada_store_vcpkg_tree()
adopt(a a8)
expect("and is stored again" _adopted)
expect_no_leftovers()

set(ENV{SCADA_VCPKG_TREES} "")
adopt(a off)
expect("without the variable nothing is reused" "NOT;_adopted")

file(REMOVE_RECURSE "${SCADA_TEST_SCRATCH_DIR}")
if(NOT SCADA_TEST_FAILED)
  message(STATUS "vcpkg trees: all cases passed")
endif()
