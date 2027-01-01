# Machine-specific build settings — one file per machine, read by every product.
#
# Before ADR 0011 these lived in a git-ignored root `CMakeUserPresets.json`:
# vcpkg triplet, ccache launchers, cppcheck's location, and on Windows the whole
# MSVC `INCLUDE`/`LIB`/`PATH` environment. With 25 products each carrying its own
# self-contained presets, replicating that block 25 times is not tenable, so it
# moves to a single file beside `build-support/` — `.scada-local.cmake`, which is
# git-ignored — and every product includes it.
#
# It is optional. A product with no local file configures with plain defaults,
# which is what a customer building an export gets.
#
# The one machine input that CANNOT live here is `VCPKG_ROOT`: presets name the
# toolchain file, and the toolchain is processed before any of this runs. That
# stays an environment variable, as vcpkg intends.
#
# See docs/adr/0011-standalone-product-builds.md and
# build-support/scada-local.cmake.example.

include_guard(GLOBAL)

# The vcpkg toolchain a preset names, checked before CMake tries to load it.
#
# Every product's `ninja` preset sets
# `"toolchainFile": "$env{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake"`, and
# CMake interpolates an unset variable to the empty string rather than
# complaining -- so a shell without `VCPKG_ROOT` asks for
# `/scripts/buildsystems/vcpkg.cmake` and gets three errors in a row, none of
# which mentions the variable:
#
#   Could not find toolchain file: "/scripts/buildsystems/vcpkg.cmake"
#   CMake was unable to find a build program corresponding to "Ninja Multi-Config"
#   CMAKE_CXX_COMPILER not set, after EnableLanguage
#
# and then leaves a ~100-line CMakeCache.txt behind, which reads as a
# configured tree at a glance and is reused by the next run. Reproduced on
# macOS 2026-09-20; filed twice, a month apart, as backlog 536 and 775 -- and
# CLAUDE.md already records a session concluding that ADR 0011's
# build-it-standalone route was broken when its shell was missing one variable.
#
# This is the only place that can say so. The toolchain file is read inside
# `project()`, before any CMake of ours runs, so no amount of machine config
# can supply the value -- which is exactly why `VCPKG_ROOT` is the one machine
# input this file cannot hold. What it CAN do is run in the prologue, before
# `project()`, and name the cause while the reader is still looking at it.
#
# Deliberately narrow. It fires only when a toolchain file was named, does not
# exist, and is a vcpkg one -- so a product configured with another toolchain,
# or with none, is untouched, and a genuine vcpkg path that resolves is never
# examined.
function(scada_check_vcpkg_toolchain)
  if(NOT CMAKE_TOOLCHAIN_FILE OR EXISTS "${CMAKE_TOOLCHAIN_FILE}")
    return()
  endif()
  if(NOT CMAKE_TOOLCHAIN_FILE MATCHES "scripts/buildsystems/vcpkg\\.cmake$")
    return()
  endif()

  if("$ENV{VCPKG_ROOT}" STREQUAL "")
    message(FATAL_ERROR
      "VCPKG_ROOT is not set, so this product's preset asked for the vcpkg "
      "toolchain at '${CMAKE_TOOLCHAIN_FILE}' -- the preset's "
      "\$env{VCPKG_ROOT} interpolated to nothing.\n"
      "Export it before configuring:\n"
      "    export VCPKG_ROOT=/path/to/vcpkg\n"
      "It cannot come from .scada-local.cmake: the toolchain file is read "
      "inside project(), before that file is included. Delete this build "
      "directory before retrying -- CMake has already written a cache here "
      "that a later run would reuse.")
  endif()

  message(FATAL_ERROR
    "VCPKG_ROOT is set to '$ENV{VCPKG_ROOT}', but the vcpkg toolchain it "
    "names does not exist:\n"
    "    ${CMAKE_TOOLCHAIN_FILE}\n"
    "Point VCPKG_ROOT at a vcpkg checkout. Delete this build directory "
    "before retrying -- CMake has already written a cache here that a later "
    "run would reuse.")
endfunction()

# Reads the local file, if there is one. Included at directory scope from
# `scada_product_base()` so it can set cache variables, compiler launchers and
# the MSVC search paths below.
macro(scada_include_local_config)
  set(_scada_local_config "")
  if(SCADA_LOCAL_CONFIG)
    set(_scada_local_config "${SCADA_LOCAL_CONFIG}")
  elseif(DEFINED ENV{SCADA_LOCAL_CONFIG})
    set(_scada_local_config "$ENV{SCADA_LOCAL_CONFIG}")
  elseif(EXISTS "${SCADA_PRODUCT_SEARCH_ROOT}/.scada-local.cmake")
    set(_scada_local_config "${SCADA_PRODUCT_SEARCH_ROOT}/.scada-local.cmake")
  endif()

  if(_scada_local_config)
    if(NOT EXISTS "${_scada_local_config}")
      message(FATAL_ERROR
        "SCADA_LOCAL_CONFIG points at '${_scada_local_config}', which does not "
        "exist.")
    endif()
    message(STATUS "Local build config: ${_scada_local_config}")
    include("${_scada_local_config}")
  endif()
  unset(_scada_local_config)
endmacro()

# Puts the MSVC toolchain's include and library directories on the compiler and
# linker COMMAND LINE, rather than in the environment.
#
# This is the part of ADR 0011 that replaces preset `environment` blocks. The
# old arrangement worked only because a configure preset carried `INCLUDE`,
# `LIB`, `LIBPATH` and `PATH` and `inheritConfigureEnvironment` handed them to
# the build subprocess — which is why invoking the build any other way died with
# `C1083: Cannot open include file: 'type_traits'`. A CMake-time local file
# cannot set a build-time environment, so the paths travel as flags instead and
# survive any invocation.
#
# `/external:I` rather than `/I`: the toolchain headers are then treated as
# external and their warnings do not trip the tree's `/WX`.
function(scada_apply_msvc_search_paths)
  if(NOT MSVC)
    return()
  endif()
  foreach(_dir IN LISTS SCADA_MSVC_INCLUDE_DIRS)
    add_compile_options("SHELL:/external:I \"${_dir}\"")
  endforeach()
  if(SCADA_MSVC_INCLUDE_DIRS)
    add_compile_options(/external:W0)
  endif()
  foreach(_dir IN LISTS SCADA_MSVC_LIB_DIRS)
    add_link_options("/LIBPATH:${_dir}")
  endforeach()
endfunction()

# --- one limit on compile jobs for all builds of this Mac --------------------

# Makes the build tree run ninja through the shared job limit
# (tools/build/job_pool.py says how it works), from the copy that
# `job_pool.py install` keeps in ~/.scada-job-pool. macOS only, with ninja 1.13
# or later, and only in the monorepo: an export has no such file.
# `-DSCADA_JOB_POOL=OFF` leaves a tree out of it; the environment variable
# SCADA_JOB_POOL=off leaves out one build.
#
# Forced into the cache, unlike most machine settings, because a tree that is
# already configured has the plain ninja there, and those are the trees that
# build. Before project(), which is where CMake looks for a make program.
macro(scada_use_job_pool)
  set(_scada_job_pool "${SCADA_PRODUCT_SEARCH_ROOT}/tools/build/job_pool.py")
  if(CMAKE_HOST_APPLE
     AND CMAKE_GENERATOR MATCHES "^Ninja"
     AND EXISTS "${SCADA_PRODUCT_SEARCH_ROOT}/.scada-tree"
     AND EXISTS "${_scada_job_pool}")
    if(NOT DEFINED SCADA_JOB_POOL OR SCADA_JOB_POOL)
      set(_scada_verb install)
    elseif(CMAKE_MAKE_PROGRAM AND NOT CMAKE_MAKE_PROGRAM MATCHES "/pool-bin/ninja$")
      set(_scada_verb "")
    else()
      # Named, since a session has the pool's ninja first on its PATH.
      set(_scada_verb real-ninja)
    endif()
    set(_scada_ninja "")
    if(_scada_verb)
      execute_process(COMMAND /usr/bin/python3 "${_scada_job_pool}" ${_scada_verb}
        OUTPUT_VARIABLE _scada_ninja OUTPUT_STRIP_TRAILING_WHITESPACE)
    endif()
    if(_scada_ninja AND NOT "${_scada_ninja}" STREQUAL "${CMAKE_MAKE_PROGRAM}")
      set(CMAKE_MAKE_PROGRAM "${_scada_ninja}" CACHE FILEPATH
        "ninja; see scada_use_job_pool()" FORCE)
      message(STATUS "Ninja: ${_scada_ninja}")
    endif()
    unset(_scada_ninja)
    unset(_scada_verb)
  endif()
  unset(_scada_job_pool)
endmacro()

# --- compile cache -----------------------------------------------------------

# Compiles through ccache, when it is installed, in a build tree that is being
# configured for the first time. macOS only, and only in the monorepo: an
# export builds with plain defaults. -DSCADA_CCACHE=OFF turns it off, and a
# launcher chosen in any other way is left alone.
#
# The products compile much of the same code, each in its own tree, and so does
# every worktree. They share results because `base_dir` makes the paths under
# the checkout relative. Two things follow; README.md has the measurements:
#
#   * precompiled headers are off, because Clang's hold absolute paths, and a
#     unit that uses one is found only by the tree that compiled it;
#   * `__FILE__` is relative too, so a source that finds its data by it carries
#     `ccache:disable` in its first lines.
#
# `hash_dir` keeps a compile with debug info to its own tree: the object names
# the directory it was compiled in, and a debugger looks for the sources there.
# It is set here because a machine's ccache.conf may turn it off.
#
# C++ modules turn the launcher off for themselves
# (core/scada_module.cmake).
macro(scada_use_ccache)
  if(CMAKE_HOST_APPLE
     AND NOT DEFINED CACHE{CMAKE_CXX_COMPILER}
     AND (NOT DEFINED SCADA_CCACHE OR SCADA_CCACHE)
     AND NOT CMAKE_C_COMPILER_LAUNCHER AND NOT CMAKE_CXX_COMPILER_LAUNCHER
     AND NOT DEFINED ENV{CMAKE_C_COMPILER_LAUNCHER}
     AND NOT DEFINED ENV{CMAKE_CXX_COMPILER_LAUNCHER}
     AND EXISTS "${SCADA_PRODUCT_SEARCH_ROOT}/.scada-tree")
    find_program(SCADA_CCACHE_EXECUTABLE ccache)
    if(SCADA_CCACHE_EXECUTABLE)
      set(_scada_launcher "${SCADA_CCACHE_EXECUTABLE}"
        "base_dir=${SCADA_PRODUCT_SEARCH_ROOT}" "hash_dir=true"
        "absolute_paths_in_stderr=true")
      set(CMAKE_C_COMPILER_LAUNCHER "${_scada_launcher}" CACHE STRING "")
      set(CMAKE_CXX_COMPILER_LAUNCHER "${_scada_launcher}" CACHE STRING "")
      set(CMAKE_DISABLE_PRECOMPILE_HEADERS ON CACHE BOOL "")
      message(STATUS "Compile cache: ${SCADA_CCACHE_EXECUTABLE}")
      unset(_scada_launcher)
    endif()
  endif()
endmacro()

# --- one copy of the vcpkg libraries per machine -----------------------------
#
# vcpkg's manifest mode gives every build tree its own `vcpkg_installed`, and
# ccache does not help there: it caches our compiles, not the unpacked
# packages. In a tree measured on macOS on 2026-12-27 they were three quarters
# of its size, so a few dozen trees fill a disk.
#
# With `SCADA_VCPKG_TREES` naming a directory (a CMake or environment
# variable), a new build tree starts from an APFS clone of a tree that the same
# library set produced before, and a finished one is cloned back for the next.
# A clone shares its blocks with the original until either side is written
# (clonefile(2)), so N trees cost about one, and each still owns its files:
#
#   * builds do not share a directory, so parallel ones cannot disturb each
#     other, and a branch with other libraries changes only its own clone;
#   * deleting a stored tree never breaks a build that started from it;
#   * vcpkg still runs. It compares every package's ABI hash with its plan and
#     reinstalls what differs, so a stale stored tree costs time, not
#     correctness.
#
# Off unless the variable is set, and macOS only: `cp -c` is what clones, and
# on a volume that cannot clone it falls back to an ordinary copy.
#
# Layout: <SCADA_VCPKG_TREES>/<key>/<hash of vcpkg/status>/ is an immutable
# tree, <key>/current names the one to start from, and <key>/<hash>.used is
# touched on every use, so that its age tells which trees can be deleted.

# The directory of stored trees, or empty when the feature is off.
function(scada_vcpkg_trees_dir out)
  set(_dir "${SCADA_VCPKG_TREES}")
  if(NOT _dir)
    set(_dir "$ENV{SCADA_VCPKG_TREES}")
  endif()
  if(NOT CMAKE_HOST_APPLE)
    set(_dir "")
  endif()
  set(${out} "${_dir}" PARENT_SCOPE)
endfunction()

# Names the library set of the product being configured: what its manifest asks
# for, the overlay ports, and the vcpkg checkout. Products whose manifests
# differ only in name share a key. An input missing here is not a correctness
# problem -- see above.
function(scada_vcpkg_tree_key out)
  file(READ "${CMAKE_SOURCE_DIR}/vcpkg.json" _manifest)
  set(_inputs "")
  foreach(_member IN ITEMS dependencies default-features features overrides
                           builtin-baseline)
    string(JSON _value ERROR_VARIABLE _error GET "${_manifest}" "${_member}")
    string(APPEND _inputs "${_member}=${_value}\n")
  endforeach()
  foreach(_variable IN ITEMS VCPKG_MANIFEST_FEATURES VCPKG_TARGET_TRIPLET
                             VCPKG_HOST_TRIPLET)
    string(APPEND _inputs "${_variable}=${${_variable}}\n")
  endforeach()
  foreach(_file IN ITEMS "${CMAKE_SOURCE_DIR}/vcpkg-configuration.json"
                         "$ENV{VCPKG_ROOT}/.git/HEAD")
    if(EXISTS "${_file}")
      file(SHA256 "${_file}" _hash)
      string(APPEND _inputs "${_hash}\n")
    endif()
  endforeach()
  set(_ports "${SCADA_PRODUCT_SEARCH_ROOT}/ports")
  file(GLOB_RECURSE _files RELATIVE "${_ports}" "${_ports}/*")
  foreach(_file IN LISTS _files)
    file(SHA256 "${_ports}/${_file}" _hash)
    string(APPEND _inputs "${_file}=${_hash}\n")
  endforeach()
  string(SHA256 _key "${_inputs}")
  string(SUBSTRING "${_key}" 0 16 _key)
  set(${out} "${_key}" PARENT_SCOPE)
endfunction()

# Clones the directory `from` to `to`, which must not exist. `to` appears only
# once it is complete. `ok` is FALSE, and nothing is left behind, if it fails.
function(scada_clone_tree from to ok)
  string(RANDOM LENGTH 8 _suffix)
  set(_partial "${to}.partial-${_suffix}")
  get_filename_component(_parent "${to}" DIRECTORY)
  file(MAKE_DIRECTORY "${_parent}")
  execute_process(COMMAND /bin/cp -cRp "${from}" "${_partial}"
    RESULT_VARIABLE _result OUTPUT_QUIET ERROR_QUIET)
  if(_result EQUAL 0)
    file(RENAME "${_partial}" "${to}" RESULT _result)
  endif()
  if(_result EQUAL 0)
    set(${ok} TRUE PARENT_SCOPE)
  else()
    file(REMOVE_RECURSE "${_partial}")
    set(${ok} FALSE PARENT_SCOPE)
  endif()
endfunction()

# Before project(): gives a build tree that has no libraries yet a clone of a
# stored tree. Any failure leaves the tree as it was, and vcpkg installs into
# it as it always did.
function(scada_adopt_vcpkg_tree)
  scada_vcpkg_trees_dir(_trees)
  # Only a tree's first configure takes part. A later one has its libraries,
  # and by then the toolchain has cached a triplet that would change the key.
  if(NOT _trees OR DEFINED VCPKG_INSTALLED_DIR
     OR EXISTS "${CMAKE_BINARY_DIR}/vcpkg_installed"
     OR NOT EXISTS "${CMAKE_SOURCE_DIR}/vcpkg.json")
    return()
  endif()
  scada_vcpkg_tree_key(_key)
  set_property(GLOBAL PROPERTY SCADA_VCPKG_TREE_STORE "${_trees}/${_key}")

  if(NOT EXISTS "${_trees}/${_key}/current")
    message(STATUS "vcpkg libraries: no stored tree for ${_key} yet")
    return()
  endif()
  file(READ "${_trees}/${_key}/current" _hash)
  scada_clone_tree("${_trees}/${_key}/${_hash}"
    "${CMAKE_BINARY_DIR}/vcpkg_installed" _ok)
  if(_ok)
    file(TOUCH "${_trees}/${_key}/${_hash}.used")
    message(STATUS "vcpkg libraries: cloned from ${_trees}/${_key}/${_hash}")
  else()
    message(STATUS "vcpkg libraries: could not clone "
      "${_trees}/${_key}/${_hash}; vcpkg will install them")
  endif()
endfunction()

# After project(), so after a successful `vcpkg install`: stores this tree's
# libraries unless the stored ones are already the same. A failure to store is
# reported and does not fail the configure.
function(scada_store_vcpkg_tree)
  get_property(_store GLOBAL PROPERTY SCADA_VCPKG_TREE_STORE)
  set(_installed "${CMAKE_BINARY_DIR}/vcpkg_installed")
  if(NOT _store OR NOT EXISTS "${_installed}/vcpkg/status")
    return()
  endif()
  # The status file lists every installed package with its ABI hash.
  file(SHA256 "${_installed}/vcpkg/status" _hash)
  string(SUBSTRING "${_hash}" 0 16 _hash)
  if(EXISTS "${_store}/current")
    file(READ "${_store}/current" _current)
    if(_current STREQUAL _hash AND IS_DIRECTORY "${_store}/${_hash}")
      return()
    endif()
  endif()
  if(NOT IS_DIRECTORY "${_store}/${_hash}")
    scada_clone_tree("${_installed}" "${_store}/${_hash}" _ok)
    # Losing the race to another configure of the same set is a success.
    if(NOT _ok AND NOT IS_DIRECTORY "${_store}/${_hash}")
      message(STATUS "vcpkg libraries: could not store them in ${_store}")
      return()
    endif()
  endif()
  file(TOUCH "${_store}/${_hash}.used")
  string(RANDOM LENGTH 8 _suffix)
  file(WRITE "${_store}/current.${_suffix}" "${_hash}")
  file(RENAME "${_store}/current.${_suffix}" "${_store}/current")
  message(STATUS "vcpkg libraries: stored in ${_store}/${_hash}")
endfunction()
