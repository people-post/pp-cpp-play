# Agent guide for pp-cpp-play

Read the [common agent guide](https://github.com/people-post/pp-specs/blob/main/agents/COMMON.md) first. This file adds
what is specific to this repository.

## What this repository is

The kit for turn-based play between people (pp-specs `programs/play`, PL001–PL012, PL014–PL016): a match's records and
their bytes, the ordered log of moves, the rules interface, commit and reveal, and two games' rules (four in a row, the
example, and Echo, for three or more seats), in `namespace pp::play` (headers under `include/play/`). It holds no
network, clock, randomness of its own, drawing or text for people (pp-specs cpp-source-layout CS026). It does not know
what carries its records or who shows a match.

## What it builds on

pp-cpp-common (`Error`/`Roe`, the binary wire profile in `common/Serialize.hpp`, `pp_fuzz_target`) and pp-cpp-crypto
(`crypto/Sha256.h`, `crypto/Hmac.h`), pinned in `cmake/PpPins.cmake`. Tests use googletest. Everything else is handed
in (the person's seed) or comes through its own two ports, the carrier and the random source (README.md).

## Docs

- [README.md](README.md): what the kit is, its ports, its headers.
- [docs/FORMAT.md](docs/FORMAT.md): the bytes a carrier carries and the kit hashes. Read it before touching
  `play/Record.h` or a hash.
- [docs/KIT.md](docs/KIT.md): how a device holds a match: the log, turns, draws, the end. Read it before touching
  `src/Match.cpp`.
- [docs/BUILD.md](docs/BUILD.md): building alone and inside another project.
- [docs/RELEASE.md](docs/RELEASE.md): versions, tags and pins.
- [tests/fuzz/README.md](tests/fuzz/README.md): the fuzz targets.

## Build, test and checks

```bash
cmake -S . -B build -DPP_PLAY_BUILD_TESTS=ON && cmake --build build && ctest --test-dir build --output-on-failure
./scripts/check_format.sh                 # clang-format 23.1.5; --fix to format
./scripts/check_common_cmake_copies.sh    # cmake/PpFetchPin.cmake is pp-cpp-common's, at the pin
python3 scripts/check_third_party_notices.py
```

Warnings are errors (`PP_PLAY_WARNINGS_AS_ERRORS`, on by default at the top level). CI builds and tests on Linux,
Windows and macOS, runs the fuzz targets under libFuzzer and the sanitizers, and builds `cmake/consumers/basic`.

## Rules here

- **The bytes are a contract.** `docs/FORMAT.md` and the code agree; a change to a record, a label, a hash's input or
  a limit changes both in one PR, with the tests' vectors. Once frozen in pp-specs, the bytes change only by a new
  `version`.
- **Rules are pure** (PL006): no clock, I/O, randomness, floating point, unordered-container order, addresses,
  unset memory or overflowing arithmetic. Anything a player computes must come out the same on every platform.
- **No new dependency.** The ground only; a need is a port in the kit's own words.
- **Everything under `include/` is public**: a change that breaks a consumer's build is a major.
- **Consumers build with warnings as errors:** deprecate in the doc comment, not with `[[deprecated]]`.

## Common tasks

| Task | Where to look |
|------|---------------|
| Change the bytes | [docs/FORMAT.md](docs/FORMAT.md) first, then `src/Record.cpp` and `tests/record_test.cpp` (the vectors) |
| A new decoder of outside bytes | its fuzz target in `tests/fuzz/` ([README](tests/fuzz/README.md)) |
| Change what a consumer sees | `CMakeLists.txt`, [docs/BUILD.md](docs/BUILD.md), `cmake/consumers/basic` |
| Release | [docs/RELEASE.md](docs/RELEASE.md): version bump last, tag the green merge commit |
