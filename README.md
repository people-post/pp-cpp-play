# pp-cpp-play

A small kit for turn-based play between people who know each other: a match's moves in order, rules as a pure
function, fair randomness by commit and reveal, and an end. Two games ship with it: four in a row, the worked example
and the kit's own test, and Echo, the first for three or more seats. The design is pp-specs [`programs/play`](https://github.com/people-post/pp-specs/tree/main/programs/play)
(PL001–PL012, PL014–PL019).

The kit draws nothing, matches no strangers, keeps no rankings and holds no stakes. It runs no network and no clock
of its own.

## What it builds on, and what it asks for

It builds on the ground only: pp-cpp-common (errors, the binary wire profile) and pp-cpp-crypto (SHA-256, and
HMAC-SHA-256 for the secrets). Everything else it needs, it is handed, or asks for through two small ports, in its own
words, which a product binds:

- **a seed** for the person: 32 secret bytes, the same on every device of theirs, which the product derives from the
  account's own key material under a label used for play alone. Every secret of a match is derived from it, so the
  kit keeps no secret and a person's devices agree.

- **a carrier** brings a match's records to its players, says which person sent each, keeps them, and gives a match's
  kept records back when asked; it says whether it took a record (taken, not now, never). It promises no order: the
  kit orders the moves itself. What it owes the kit is pp-specs PL017, each requirement with the case that breaks it. A
  conversation is the first carrier; a list in memory serves two people at one screen, or a person against the
  machine.
- **a random source** gives an invitation's nonce, the one thing the kit draws. The kit never asks the system for
  randomness itself, so it stays deterministic and its tests give it fixed bytes.

## Contents

| Header | What |
|--------|------|
| `play/Hash.h` | The labelled hashes and the ids made from them (`MatchId`, `MoveHash`, `StateHash`) |
| `play/Record.h` | Invitations, acceptances and moves, and their bytes ([docs/FORMAT.md](docs/FORMAT.md)) |
| `play/Seed.h` | The person's seed and the secrets derived from it |
| `play/Match.h` | One match on one device: the records received, the log it settles on, the state, what to send, and what to keep to go on after a restart (`keep`, `resume`) ([docs/KIT.md](docs/KIT.md)) |
| `play/Rules.h` | A game as pure functions (`Rules`), turns and outcomes |
| `play/RandomSource.h` | The random source port (an invitation's nonce) |
| `play/games/FourInARow.h` | Four in a row's rules: the worked example |
| `play/games/Echo.h` | Echo's rules (a working name): rounds of three to eight seats, topics and options in the open, every seat's answer sealed at once |
| `play/Carrier.h` | The carrier port, and `exchange`, which hands a match's records between it and a carrier, storing what the match keeps before it sends |
| `play/InMemory.h` | A carrier that is a list in memory: two people at one screen |
| `play/Computer.h` | A computer player: whatever its seat has to do, from the moves the rules list |

## The bytes

[docs/FORMAT.md](docs/FORMAT.md): what a carrier carries and what the kit hashes. It is proposed here and becomes a
pp-specs contract, with frozen vectors, once a carrier other than a list in memory carries it.

## Versions, build and consuming

Tags are `vX.Y.Z` on `main` ([docs/RELEASE.md](docs/RELEASE.md)). Building, testing and adding it to another project:
[docs/BUILD.md](docs/BUILD.md). Pin a release tag and link `pp::play`.

**Every device of a match runs the same release.** Every device settles a match's log by the kit's rules, and a release
that changes them can settle the same records differently from the one before: 0.7.0 (pp-specs PL018, PL019) picks
another step than 0.6.0 where, in a match of two, a seat's own draw offer or give-up and the other seat's answer compete
at one index. And 0.7.0 changes the bytes: a reveal after index 0 lists the moves of the step it names
([docs/FORMAT.md](docs/FORMAT.md) § Move), which 0.6.0 refuses. So a match is played by all its devices on one release
of the kit: a match begun on 0.6.0 does not continue on 0.7.0, which refuses the bytes 0.6.0 kept for it
(`Match::resume`). A product moves all its devices to a release together, and ends or abandons the matches begun on the
one before.

## Releasing and contributing

Every change is a pull request to `main` with the `required` check green and one approving review. The agent guide
for this repository is [AGENTS.md](AGENTS.md).
