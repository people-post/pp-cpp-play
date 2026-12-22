# Building pp-cpp-play

## On its own

```bash
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

As the top-level project it builds its tests (`PP_PLAY_BUILD_TESTS`, on by default there), which fetch googletest.
pp-cpp-common and pp-cpp-crypto come in at the pins in [`cmake/PpPins.cmake`](../cmake/PpPins.cmake);
`-DPP_CPP_COMMON_SOURCE_DIR=<checkout>` or `-DPP_CPP_CRYPTO_SOURCE_DIR=<checkout>` builds against a local one instead,
and `-DPP_SIBLINGS_DIR=..` against checkouts beside this one.

The fuzz targets under libFuzzer and the sanitizers: [tests/fuzz/README.md](../tests/fuzz/README.md).

## Inside another project

Add the repository's root, at a release tag (pp-specs
[cpp-source-layout § 8](https://github.com/people-post/pp-specs/blob/main/programs/cpp-source-layout/README.md)):

```cmake
include(FetchContent)
FetchContent_Declare(pp_cpp_play
  GIT_REPOSITORY https://github.com/people-post/pp-cpp-play.git
  GIT_TAG vX.Y.Z)
FetchContent_MakeAvailable(pp_cpp_play)   # or add_subdirectory(<checkout>), or pp_pin + pp_pin_make_available
target_link_libraries(your_target PRIVATE pp::play)
```

What it needs and what it reads:

- **CMake** 3.24 or newer.
- **Languages:** C and C++ (`project()` must enable both: pp-cpp-crypto builds C libraries). **C++20**, which it
  requires of its own target only. On Windows x64, pp-cpp-crypto's BoringSSL wants NASM (its `docs/BUILD.md`).
- **pp-cpp-common** v1.14.0 or newer and **pp-cpp-crypto** v2.2.0 or newer (`crypto/Sha256.h`). A build that already
  has `pp_common` or `pp_crypto` keeps its own; a build that pinned them first (`pp_pin`) keeps its tags; otherwise
  this repository's pins are fetched.
- **Windows:** `pp::play` carries `NOMINMAX`. It does not choose the MSVC runtime library.
- **Options:** `PP_PLAY_BUILD_TESTS` (default: on only as the top-level project; with it on, a googletest the build
  already has, `GTest::gtest`, is used as it is, otherwise googletest 1.14.0 comes in under this repository's binary
  folder), `PP_PLAY_WARNINGS_AS_ERRORS` (its own targets only; default: the shared `PP_WARNINGS_AS_ERRORS` when the
  build sets it, otherwise on only as the top-level project), and the pins' variables (`PP_CPP_COMMON_GIT_TAG`,
  `PP_CPP_COMMON_SOURCE_DIR`, `PP_CPP_CRYPTO_GIT_TAG`, `PP_CPP_CRYPTO_SOURCE_DIR`).
- It sets no cache value of anyone else's and no directory-wide definitions.

CI's `consumer` job configures and builds [`cmake/consumers/basic`](../cmake/consumers/basic/CMakeLists.txt), a project
that defines its own googletest first and then adds this repository this way, and configures it again with the tests
on.

## Pins

[`cmake/PpFetchPin.cmake`](../cmake/PpFetchPin.cmake) is a byte-for-byte copy of pp-cpp-common's, the canonical one, at
the pinned tag; `scripts/check_common_cmake_copies.sh` checks it (CI's format job). A change to it goes to pp-cpp-common
first.

## Checks before a pull request

The ones CI's format job runs: `./scripts/check_format.sh` (clang-format 23.1.5), `./scripts/check_common_cmake_copies.sh`,
`python3 scripts/check_third_party_notices.py`.
