# Fuzz targets of the kit's decoders of outside bytes and of its rules (pp-specs cpp-source-layout CS027), built by
# pp-cpp-common's pp_fuzz_target() (its docs/FUZZ.md): with -DPP_FUZZ=ON (clang) libFuzzer runs each from a fixed seed
# on every pull request; in every other build each replays its seeds as a test. README.md lists them.

if(NOT COMMAND pp_fuzz_target)
  message(FATAL_ERROR "pp-cpp-play's fuzz targets need pp_fuzz_target() from pp-cpp-common >= v1.14.0")
endif()

foreach(_target IN ITEMS record four_in_a_row echo match match3 kept)
  pp_fuzz_target(pp_play_fuzz_${_target}
    SOURCES ${_target}_fuzz.cpp
    LINK pp_play
    SEEDS ${_target})
endforeach()
