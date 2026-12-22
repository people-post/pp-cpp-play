# A minimal project that adds pp-cpp-play the documented way (docs/BUILD.md), after its own googletest, as a project
# outside pp would (pp-specs cpp-source-layout CS019). CI configures and builds it; with -DPP_PLAY_BUILD_TESTS=ON it
# also checks that pp-cpp-play's tests take this googletest instead of adding a second one.
#
#   cmake -S cmake/consumers/basic -B build-consumer [-DPP_CPP_PLAY_DIR=<checkout>]

cmake_minimum_required(VERSION 3.24)
# C as well as C++: pp-cpp-play's pp-cpp-crypto builds C libraries.
project(pp_play_consumer LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# The consumer's own googletest, made available before pp-cpp-play.
include(FetchContent)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_Declare(googletest GIT_REPOSITORY https://github.com/google/googletest.git GIT_TAG v1.14.0)
FetchContent_MakeAvailable(googletest)

get_filename_component(_default_dir "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
set(PP_CPP_PLAY_DIR "${_default_dir}" CACHE PATH "The pp-cpp-play checkout to add")
add_subdirectory("${PP_CPP_PLAY_DIR}" pp-cpp-play)

if(TARGET pp_play_test AND NOT PP_PLAY_BUILD_TESTS)
  message(FATAL_ERROR "pp-cpp-play added its tests inside another project's build")
endif()
foreach(_lib IN ITEMS pp_common_test pp_crypto_test)
  if(TARGET ${_lib})
    message(FATAL_ERROR "pp-cpp-play's dependencies added their tests (${_lib}) inside another project's build")
  endif()
endforeach()

add_executable(pp_play_consumer main.cpp)
target_link_libraries(pp_play_consumer PRIVATE pp::play)
