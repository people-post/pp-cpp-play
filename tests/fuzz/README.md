# The kit's fuzz targets

Every decoder of bytes someone else wrote has a fuzz target (pp-specs cpp-source-layout CS027, § 15), and so do the
rules, which every player must compute alike (pp-specs `programs/play` PL006). They are built by pp-cpp-common's
`pp_fuzz_target()` (its `docs/FUZZ.md`): in the fuzz build (`-DPP_FUZZ=ON`, clang, the sanitizers) each runs its
seeds and a fixed number of inputs from a fixed seed; in every other build each replays its seeds as a test.

```sh
CC=clang CXX=clang++ cmake -S . -B build-fuzz -DCMAKE_BUILD_TYPE=Release -DPP_FUZZ=ON \
  -DCMAKE_C_FLAGS="-fsanitize=address,undefined,fuzzer-no-link -fno-sanitize-recover=undefined -fno-omit-frame-pointer" \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined,fuzzer-no-link -fno-sanitize-recover=undefined -fno-omit-frame-pointer"
cmake --build build-fuzz --target pp_fuzz_targets
ctest --test-dir build-fuzz -L fuzz --output-on-failure
```

| Who sends it | Decoder | Target |
|---|---|---|
| Any player, through the carrier | A record: `decode` (`play/Record.h`); what decodes encodes back to the same bytes | `record` |
| This device's own store | What a device keeps to go on: `Match::resume` refuses it whole, or gives a match whose kept bytes resume to the same | `kept` |

| Rules or log | What a target checks | Target |
|---|---|---|
| Four in a row (`play/games/FourInARow.h`) | Any moves, played twice from the same start, give the same state; the state keeps its size, one piece per move taken, and a turn exactly while the game goes on | `four_in_a_row` |
| Echo (`play/games/Echo.h`) | Any moves by any seat of the turn, from any number of seats and rounds, played twice from the same start, give the same state; every state is one of the game's and fits its size, has a turn exactly while the game goes on, and an ending and a give-up score it | `echo` |
| A match (`play/Match.h`) | Three devices, two of Alice's and one of Bob's, play four in a row or chance rounds (commit and reveal); they act, cross, move twice at one index, build on one of two moves, deliver late and to one device at a time, and restart from what they kept as the input says, and what they keep always resumes; at the end every device is given every record again until a pass brings nothing new, as `exchange()` does; everything sent, handed to fresh devices in the order sent and in reverse, settles on the same log length, state and outcome as every player's device (unless one seat made more moves at one index than a match holds, docs/FORMAT.md § Limits), and each holds what settling from index 0 gives | `match` |

## Seeds

`tests/fuzz/<target>/`, one input per file: the records of the tests' examples, and for the rules games played to a win, a draw and with refused moves. An input kept after a fault is named
for what it found and stays.
