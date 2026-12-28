# The bytes of a match

What a carrier carries for a match, and what the kit hashes. Proposed in this repository's first release; frozen,
with vectors, as a pp-specs contract once a carrier other than a list in memory carries it (pp-specs
`programs/play`, phase 2). Until then it may change; after, it changes only by a new version (`version` below).

## Encoding

The pp Binary Wire Profile, as pp-cpp-common's `common/Serialize.hpp` writes it:

- an unsigned integer is big-endian, at its fixed width (`u8`, `u32`, `u64`);
- a byte string is a `u64` length, then the bytes;
- a list is a `u64` count, then the items;
- a fixed array (a hash, a secret: 32 bytes) is its bytes, with no length.

A value has one encoding, so the bytes a player received are the bytes every other player hashes. A decoder refuses
trailing bytes and any value outside the limits below; a record over 4096 bytes is refused unread.

A label is ASCII, written as its bytes with no length and no terminator, and the fields follow it directly. A hash is
SHA-256.

## A record

Everything a carrier carries for a match is a record:

| Field | Type | |
|-------|------|---|
| `version` | `u8` | `1` |
| `kind` | `u8` | `1` invitation, `2` acceptance, `3` move |
| body | | by kind, below |

Any other version or kind is refused.

### Invitation (`kind` 1)

| Field | Type | |
|-------|------|---|
| `game` | byte string | the game's id, 1 to 64 bytes of `a-z`, `0-9` and `-` |
| `rules` | `u32` | the rules version, 1 or more |
| `options` | byte string | the game's options, up to 256 bytes (the game's own encoding; empty for none) |
| `players` | list of byte strings | 2 to 8 players in seat order, each the carrier's id for a person (1 to 128 bytes), all different |
| `inviter` | `u8` | the inviter's seat, below the number of players |
| `start` | 32 bytes | the inviter's commitment for who starts: `SHA-256("pp-play-start-v1" ‖ secret)`, the secret derived from the nonce (§ Secrets) |
| `nonce` | 32 bytes | drawn at random by the inviting device |

**The match's id** is `SHA-256("pp-play-match-v1" ‖ invitation)`, over the invitation record as it travels. The nonce
is 32 random bytes, so two invitations never share an id. The carrier must say the invitation comes from the
inviter's person.

### Acceptance (`kind` 2)

| Field | Type | |
|-------|------|---|
| `match` | 32 bytes | the match's id |
| `seat` | `u8` | the accepting seat: below the number of players, not the inviter's |
| `secret` | 32 bytes | the accepter's start secret, derived from its seed (§ Secrets), in the clear |

The carrier must say the acceptance comes from that seat's person. An acceptance is not withdrawn.

**An acceptance's hash** is `SHA-256("pp-play-accept-v1" ‖ acceptance)`, over the acceptance record as it travels.
The acceptances that count are the ones the move at index 0 names (below): until it is made, the inviter holding two
from one seat names the one with the lower hash; one that arrives after it is held like any record of its person,
and counts only for a start that names it.

### Move (`kind` 3)

| Field | Type | |
|-------|------|---|
| `match` | 32 bytes | the match's id |
| `index` | `u64` | its place in the log, from 0 |
| `previous` | 32 bytes | the hash of the step at `index − 1` (below); at index 0, the match's id |
| `seat` | `u8` | the seat that makes it, below the number of players |
| `state` | 32 bytes | the hash of the state it is made in (below) |
| `action` | `u8` | `1` play, `2` commit, `3` reveal, `4` give up, `5` offer a draw, `6` accept a draw, `7` end |
| `payload` | byte string | by action, below; up to 1024 bytes |
| `step` | `u8` count, then 32 bytes each | a reveal after index 0 only: the hashes of the moves of the step it names, in seat order, 1 to 8 of them; no other move has this field |

| Action | Payload |
|--------|---------|
| play | the game's encoding of the move (the game sets a smaller limit if it wants) |
| commit | 32 bytes: the commitment (below) |
| reveal | 32 bytes of secret, then the sealed payload (up to 992 bytes; none for chance alone) |
| give up, offer a draw, accept a draw, end | empty: an end move names no seats (pp-specs PL014), so a seat's devices make one end move at an index after a given step |

**A move's hash** is `SHA-256("pp-play-move-v1" ‖ move)`, over the move record as it travels.

**A reveal's `step`** lists the moves of the step its `previous` names, so the step's hash is the hash of that list
(below): a reveal whose list does not give its `previous`, has none or more than 8, or a list on any other move, is
refused from its bytes alone, by the encoder and the decoder. After a step of one, the list is that move alone, whose
hash is `previous`. A device forms the step a reveal names from exactly those moves, once it holds each of them, they
fit after one step, and the reveal opens its own seat's commitment among them (pp-specs PL019): it never has to search
for which commitments a reveal's step holds. The commitment is not changed: it still covers the secret and the sealed
payload. A device on 0.6.0, which knows no list, refuses such a reveal as a record followed by bytes, and so misreads
none.

**A step** is what an index of the log holds: one move of each seat the turn names, all with the same `index`,
`previous` and `state` (pp-specs PL014). A move outside the turn (giving up, offering or accepting a draw) is a step
of one. **A step's hash**, the one the next index's `previous` names, is the move's own hash for a step of one, and
`SHA-256("pp-play-step-v1" ‖ h₀ ‖ h₁ ‖ …)` for a step of more, over its moves' hashes in seat order. So a match where
every turn names one seat (four in a row) has the bytes it had before steps. An end move is never in a step: nothing
names it as `previous`.

**The move at index 0** is the inviter's start, made once every other seat has accepted: action reveal, and its payload
is the inviter's start secret, then the hashes of the acceptances it answers, one per other seat, in seat order
(32 bytes each). It fits only if the secret matches the invitation's `start` and each hash is that of an acceptance
of that seat received with that seat's person as its sender. So the chain fixes which acceptances count.
A person's devices make the same acceptance, so the inviter holds two of one seat only when they came from different
seeds (a device not yet given the account's new key). Which it names is then the inviter's choice: this kit names the
one with the lower hash, but a receiver may not hold both and does not check it. It can only cost the person who
accepted twice, and only in who starts.

## Secrets

Every secret of a match is derived from the person's **seed**: 32 secret bytes, the same on every device of the
person, which the product derives from the account's own key material under a label used for play alone (pp-specs
PL010). The seed never travels and is never stored by the kit. A secret is

`HMAC-SHA-256(key = seed, "pp-play-derive-v1" ‖ u8 purpose ‖ fields)`

| Purpose | | Fields |
|---------|---|--------|
| `0` | the inviter's start secret | `nonce` |
| `1` | an acceptance's secret | `match ‖ u8 seat` |
| `2` | a seat's secret in an exchange | `match ‖ u64 exchange ‖ previous ‖ u8 seat ‖ sealed payload` |

where `exchange` is the index of the exchange's step of commitments and `previous` the hash of the step before it, and
the sealed payload is the seat's choice (none for chance). A secret names everything it is for: the step before the
exchange, so that the secret differs across a fork before the exchange (were the log replaced from such a fork, the
exchange would begin again at the same index, and a secret revealed on the first branch would otherwise be the seat's
secret on the second); the sealed payload, so that two different choices of one seat never share a secret. Across a
fork inside the exchange (two moves of one seat in one of its steps) a seat's secret for the same choice is the same. A
person's devices at the same place derive the same secret, so they make the same acceptance, the same start and, for
chance, the same commitment: one record.

Nothing in the checks below depends on another player deriving honestly: a receiver checks a secret only against its
commitment.

## Values made from secrets

| Value | |
|-------|---|
| who starts | `SHA-256("pp-play-chance-v1" ‖ match ‖ u64 0 ‖ s₀ ‖ s₁ ‖ …)`: every seat's start secret, in seat order (the inviter's from index 0, the others' from the acceptances index 0 names); the game's first state is made from it |
| a commitment | `SHA-256("pp-play-commit-v1" ‖ match ‖ u64 exchange ‖ u8 seat ‖ secret ‖ sealed payload)`, where `exchange` is the index of the exchange's step of commitments |
| chance in a match | `SHA-256("pp-play-chance-v1" ‖ match ‖ u64 exchange ‖ s₀ ‖ s₁ ‖ …)`: the revealed secrets of the seats in that exchange, in seat order |

Every value names its match and the place in the log where its exchange began, so no value can stand for another.
Every secret is derived from a seed (§ Secrets); the one value drawn is the invitation's nonce, which the kit takes
from the random source a product gives it. The kit draws none of its own.

## The state hash

`SHA-256("pp-play-state-v1" ‖ u64 index ‖ the game's state encoding)`: the state after the steps before `index`,
as the game encodes it (one encoding, with its own limit; a state never travels, it is only hashed). Before index 0
there is no game state yet (the first state is made from who starts, which index 0 completes): the state at index 0
is no bytes, so its hash is `SHA-256("pp-play-state-v1" ‖ u64 0)`. A move whose
`state` differs from the receiver's own is the players being out of step, which is reported, not a bad move.

## Limits

| What | Limit |
|------|-------|
| a record | 4096 bytes |
| `game` | 1 to 64 bytes, `a-z 0-9 -` |
| `options` | 256 bytes |
| `players` | 2 to 8; each id 1 to 128 bytes, all different |
| `inviter`, `seat` | below the number of players (a move's and an acceptance's, against their match) |
| a move's `payload` | 1024 bytes |
| a move's `step` | on a reveal after index 0 only, which must have one: 1 to 8 hashes, whose step hash is its `previous` |
| a reveal's sealed payload | 992 bytes |
| `rules` | 1 or more |
| a move's `index` | below 512: a match is at most 512 indices long (pp-specs PL017) |
| steps of the turn | 376 in a match, the start included: there the match ends, scored as an ending; every game's rules end it before (pp-specs PL017, amended 2026-12-24) |
| indices a seat takes outside the turn | 16 in a match, counted along the steps the step judged rests on (on each branch apart; an offer that lost its index and was made again counts once): a draw offer takes 1, and 1 more for each acceptance it can draw that does not complete it (players − 1 in all); a further offer is refused. With a give-up's for each seat, the 376 and 8 × 16 leave a move that ends a match an index below 512 |

What a device holds of a match besides its log is bounded too, so that no one can make it hold moves without end. Up
to that bound it holds every record it is given and pushes none out (pp-specs PL018), so devices given the same records
hold the same, whatever the order they came in:

| What a match holds | Limit |
|--------------------|-------|
| who sends a record | only the person of its seat; a record from anyone else is refused |
| a move's `index` | below 512, as above; a move at a later one is refused for good. Any index below it is held, however far past the log, on any branch |
| records of one person | 4096 in one match, moves, end moves and acceptances together, at any index and as many at one index as the person sends. A carrier takes no more than that either, counted without reading them (pp-specs PL017 C7), and answers "never" past it; a device given more by a carrier that breaks that refuses the rest |
| acceptances | every one is held, before the start or after it, like any record of its person; a start counts only those it names |

An honest seat needs about one record per index: three devices of one person playing a whole match apart make at most
1536. The kit no longer limits what it holds of a seat at one index, its acceptances, or how far past the log a move
may be (pp-specs PL018 says why): `play::limit::kHeldPerSeat` and `kAheadOfLog` limit nothing and go at the next
major.

**The steps a device forms** are bounded by the records it holds. A step of one is formed from each move that fits. A
step of several is formed from each seat's lowest-hash move that fits, and from the moves each reveal at the next index
lists (pp-specs PL018, PL019): a step for each reveal held, the one it names, and the lowest-hash step for each move of
the turn held once every seat has one, so at most one step hashed per record held, in any order and whatever a seat
sends. A formed step is one application of the rules. The device keeps them in a tree and settles a record along its
path to the start ([KIT.md](KIT.md) § The log): seven seats of eight each sending 4094 moves as forks, 28,658 records,
take a device about 0.6 s on a desktop; seven seats of eight each sending 2047 commitments and a reveal listing a step
of each hash at most a step per record, whichever order they come in (`tests/flood_test.cpp`).
