# Minimal downstream consumer used by CMakePackageTest.sh to exercise
# find_package(FlatBuffers) against differently-packaged installs (static
# only, shared only, dual static+shared, flatc only) and the
# component/variable/BUILD_SHARED_LIBS precedence chain in
# flatbuffers-config.cmake.
#
# This project is never add_subdirectory()'d into the main flatbuffers
# build; it is always configured standalone, against an install tree, with
# CMAKE_PREFIX_PATH pointing at the package under test.
cmake_minimum_required(VERSION 3.18)
project(flatbuffers_consumer_test CXX)

set(FLATBUFFERS_CONSUMER_TEST_PACKAGE_NAME "FlatBuffers" CACHE STRING
    "Package name to pass to find_package (e.g. FlatBuffers or flatbuffers)")
set(FLATBUFFERS_CONSUMER_TEST_COMPONENTS "" CACHE STRING
    "Required COMPONENTS argument to pass to find_package, if any")
set(FLATBUFFERS_CONSUMER_TEST_OPTIONAL_COMPONENTS "" CACHE STRING
    "OPTIONAL_COMPONENTS argument to pass to find_package, if any")
option(FLATBUFFERS_CONSUMER_TEST_SECOND_FIND
    "Invoke find_package a second time in the same scope" OFF)
set(FLATBUFFERS_CONSUMER_TEST_SECOND_COMPONENTS "" CACHE STRING
    "Required COMPONENTS for the second find_package call, if any")
set(FLATBUFFERS_CONSUMER_TEST_SECOND_OPTIONAL_COMPONENTS "" CACHE STRING
    "OPTIONAL_COMPONENTS for the second find_package call, if any")
option(FLATBUFFERS_CONSUMER_TEST_FLATC_ONLY
    "Verify a flatc-only install instead of linking flatbuffers::flatbuffers" OFF)

set(_fb_find_args ${FLATBUFFERS_CONSUMER_TEST_PACKAGE_NAME} CONFIG REQUIRED)
if(FLATBUFFERS_CONSUMER_TEST_COMPONENTS)
  list(APPEND _fb_find_args COMPONENTS ${FLATBUFFERS_CONSUMER_TEST_COMPONENTS})
endif()
if(FLATBUFFERS_CONSUMER_TEST_OPTIONAL_COMPONENTS)
  list(APPEND _fb_find_args OPTIONAL_COMPONENTS ${FLATBUFFERS_CONSUMER_TEST_OPTIONAL_COMPONENTS})
endif()
find_package(${_fb_find_args})

if(FLATBUFFERS_CONSUMER_TEST_SECOND_FIND)
  set(_fb_second_args ${FLATBUFFERS_CONSUMER_TEST_PACKAGE_NAME} CONFIG REQUIRED)
  if(FLATBUFFERS_CONSUMER_TEST_SECOND_COMPONENTS)
    list(APPEND _fb_second_args COMPONENTS ${FLATBUFFERS_CONSUMER_TEST_SECOND_COMPONENTS})
  endif()
  if(FLATBUFFERS_CONSUMER_TEST_SECOND_OPTIONAL_COMPONENTS)
    list(APPEND _fb_second_args OPTIONAL_COMPONENTS ${FLATBUFFERS_CONSUMER_TEST_SECOND_OPTIONAL_COMPONENTS})
  endif()
  find_package(${_fb_second_args})
endif()

# Verify flatbuffers-config.cmake does not leak internal _FlatBuffers_* variables.
get_cmake_property(_fb_all_vars VARIABLES)
foreach(_fb_var IN LISTS _fb_all_vars)
  if(_fb_var MATCHES "^_FlatBuffers_")
    message(FATAL_ERROR "flatbuffers-config.cmake leaked internal variable: ${_fb_var}")
  endif()
endforeach()

set(_fb_pkg "${FLATBUFFERS_CONSUMER_TEST_PACKAGE_NAME}")
message(STATUS "${_fb_pkg}_static_FOUND = ${${_fb_pkg}_static_FOUND}")
message(STATUS "${_fb_pkg}_shared_FOUND = ${${_fb_pkg}_shared_FOUND}")
foreach(_fb_opt IN LISTS FLATBUFFERS_CONSUMER_TEST_OPTIONAL_COMPONENTS
                         FLATBUFFERS_CONSUMER_TEST_SECOND_OPTIONAL_COMPONENTS)
  if(NOT _fb_opt STREQUAL "static" AND NOT _fb_opt STREQUAL "shared")
    message(STATUS "${_fb_pkg}_${_fb_opt}_FOUND = ${${_fb_pkg}_${_fb_opt}_FOUND}")
  endif()
endforeach()

if(FLATBUFFERS_CONSUMER_TEST_FLATC_ONLY)
  if(TARGET flatbuffers::flatbuffers)
    message(FATAL_ERROR "Unexpected flatbuffers::flatbuffers target in flatc-only install")
  endif()
  if(NOT TARGET flatbuffers::flatc)
    message(FATAL_ERROR "Expected flatbuffers::flatc target in flatc-only install")
  endif()
  if(NOT COMMAND build_flatbuffers)
    message(FATAL_ERROR "Expected build_flatbuffers command from BuildFlatBuffers.cmake")
  endif()
  message(STATUS "flatc-only package verified")
else()
  add_executable(consumer_canonical consumer.cpp)
  target_link_libraries(consumer_canonical PRIVATE flatbuffers::flatbuffers)

  if(TARGET flatbuffers::flatbuffers_shared)
    add_executable(consumer_legacy_shared consumer.cpp)
    target_link_libraries(consumer_legacy_shared PRIVATE flatbuffers::flatbuffers_shared)
  endif()

  get_target_property(FLATBUFFERS_CONSUMER_TEST_TYPE flatbuffers::flatbuffers TYPE)
  message(STATUS "flatbuffers::flatbuffers TYPE = ${FLATBUFFERS_CONSUMER_TEST_TYPE}")
endif()
