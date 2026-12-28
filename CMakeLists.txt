cmake_minimum_required(VERSION 3.24)
# C as well as C++: pp-cpp-crypto builds C libraries (its docs/BUILD.md).
project(pp-cpp-play VERSION 0.6.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Tests are this repository's own CI's: on when it is the top-level project, off inside another project's build
# (pp-specs cpp-source-layout CS014).
option(PP_PLAY_BUILD_TESTS "Build pp-cpp-play tests" ${PROJECT_IS_TOP_LEVEL})
# Compiler warnings fail the build at the top level (CI), and inside another project only when its root asks for it
# with the shared PP_WARNINGS_AS_ERRORS (pp-specs cpp-source-layout CS014, CS018).
if(DEFINED PP_WARNINGS_AS_ERRORS)
  set(_pp_play_werror_default ${PP_WARNINGS_AS_ERRORS})
else()
  set(_pp_play_werror_default ${PROJECT_IS_TOP_LEVEL})
endif()
option(PP_PLAY_WARNINGS_AS_ERRORS "Treat compiler warnings as errors for pp-cpp-play targets" ${_pp_play_werror_default})

# pp-cpp-common and pp-cpp-crypto at the pins in cmake/PpPins.cmake (read by path: a consumer's own PpPins on the
# module path is not this one), or local checkouts (PP_CPP_COMMON_SOURCE_DIR, PP_CPP_CRYPTO_SOURCE_DIR,
# PP_SIBLINGS_DIR). A build that already has their targets keeps them, and a build that pinned them first keeps its
# tags (CS016).
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/PpPins.cmake")
if(NOT TARGET pp_common)
  pp_pin_make_available(pp-cpp-common)
endif()
if(NOT TARGET pp_crypto)
  pp_pin_make_available(pp-cpp-crypto)
endif()
foreach(_target IN ITEMS pp_common pp_crypto)
  if(NOT TARGET ${_target})
    message(FATAL_ERROR "pp-cpp-play requires target ${_target}")
  endif()
endforeach()

function(pp_play_apply_warnings target)
  if(MSVC)
    target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(${target} PRIVATE /W4 /wd4100 /wd4458)
    if(PP_PLAY_WARNINGS_AS_ERRORS)
      target_compile_options(${target} PRIVATE /WX)
    endif()
  elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU|AppleClang")
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wno-missing-field-initializers -Wno-unused-parameter)
    if(PP_PLAY_WARNINGS_AS_ERRORS)
      target_compile_options(${target} PRIVATE -Werror)
    endif()
  endif()
endfunction()

add_library(pp_play STATIC
  src/Carrier.cpp
  src/Computer.cpp
  src/Hash.cpp
  src/Keep.cpp
  src/Match.cpp
  src/games/Echo.cpp
  src/games/FourInARow.cpp
  src/Record.cpp
  src/Seed.cpp)
add_library(pp::play ALIAS pp_play)
target_include_directories(pp_play PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
target_link_libraries(pp_play PUBLIC pp_common PRIVATE pp_crypto)
if(MSVC)
  target_compile_definitions(pp_play PUBLIC NOMINMAX)
endif()
pp_play_apply_warnings(pp_play)

include(GNUInstallDirs)
install(TARGETS pp_play
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

if(PP_PLAY_BUILD_TESTS)
  enable_testing()
  # googletest: a build that already has one (a consumer's own) keeps it (CS015); otherwise pp's version, under this
  # directory's binary folder. Its options are plain variables, which its option() and set(CACHE) honour.
  if(NOT TARGET GTest::gtest)
    include(FetchContent)
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
    set(CMAKE_POLICY_DEFAULT_CMP0126 NEW)
    set(gtest_force_shared_crt ON)
    set(INSTALL_GTEST OFF)
    FetchContent_Declare(
      googletest
      GIT_REPOSITORY https://github.com/google/googletest.git
      GIT_TAG v1.14.0
      SOURCE_DIR ${CMAKE_CURRENT_BINARY_DIR}/_deps/googletest-src
      BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR}/_deps/googletest-build
      SUBBUILD_DIR ${CMAKE_CURRENT_BINARY_DIR}/_deps/googletest-subbuild
    )
    FetchContent_MakeAvailable(googletest)
  endif()
  add_executable(pp_play_test
    tests/any_records_test.cpp
    tests/double_test.cpp
    tests/ending_test.cpp
    tests/exchange_test.cpp
    tests/flood_test.cpp
    tests/carrier_test.cpp
    tests/in_memory_test.cpp
    tests/echo_test.cpp
    tests/four_in_a_row_test.cpp
    tests/hash_test.cpp
    tests/held_test.cpp
    tests/match_test.cpp
    tests/record_test.cpp
    tests/requirements_test.cpp
    tests/resume_test.cpp
    tests/known_limit_test.cpp
    tests/seed_test.cpp)
  target_link_libraries(pp_play_test PRIVATE GTest::gtest GTest::gtest_main pp_play pp_crypto)
  pp_play_apply_warnings(pp_play_test)
  include(GoogleTest)
  gtest_discover_tests(pp_play_test DISCOVERY_TIMEOUT 60 DISCOVERY_MODE PRE_TEST)
  add_subdirectory(tests/fuzz)
endif()
