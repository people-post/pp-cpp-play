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
from one seat names the one with the lower hash; after it, another acceptance from that seat is refused.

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

| Action | Payload |
|--------|---------|
| play | the game's encoding of the move (the game sets a smaller limit if it wants) |
| commit | 32 bytes: the commitment (below) |
| reveal | 32 bytes of secret, then the sealed payload (up to 992 bytes; none for chance alone) |
| give up, offer a draw, accept a draw, end | empty: an end move names no seats (pp-specs PL014), so a seat's devices make one end move at an index after a given step |

**A move's hash** is `SHA-256("pp-play-move-v1" ‖ move)`, over the move record as it travels.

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
| a reveal's sealed payload | 992 bytes |
| `rules` | 1 or more |
| a move's `index` | below 512: a match is at most 512 indices long (pp-specs PL017) |
| steps of the turn | 376 in a match, the start included: there the match ends, scored as an ending; every game's rules end it before (pp-specs PL017, amended 2026-12-24) |
| indices a seat takes outside the turn | 16 in a match, counted on the log: a draw offer takes 1, and 1 more for each acceptance it can draw that does not complete it (players − 1 in all); a further offer is refused. With a give-up's for each seat, the 376 and 8 × 16 leave a move that ends a match an index below 512 |

What a device holds of a match besides its log is bounded too, so that no one can make it hold moves without end:

| What a match holds | Limit |
|--------------------|-------|
| who sends a move | only the person of the move's seat; a move from anyone else is refused |
| how far ahead | a move's `index` at most 64 past the log's length; one further is refused for now, and the carrier brings it again once the log has caught up |
| one seat at one index | 4 moves held (a person's devices, and a move made again after losing its index), end moves not counted; a further different one is refused |
| one seat's end moves at one index | held only after the log's step below and fitting there (its state); one after a step not held, or in another state, is refused for now and taken when the carrier gives it again. 4 held, apart from its other moves: one per step the log has had below, so passing 4 takes the log below changing that often |
| acceptances of one seat | 4 held; a further different one is refused |
| records of one person | a device makes no more than 4096 in one match: 4 moves and 4 end moves at each of 512 indices, the most the match holds of one seat. A carrier takes no more than that either, counted without reading them (pp-specs PL017 C7), and answers "never" past it |

A person's devices make one acceptance, so an honest seat never comes near the acceptance limit. Moves at one index
are different: a person acting on several devices out of touch with each other, across forks and restarts, can pass 4
at one index without cheating, though it is rare. Past it, which 4 a device holds depends on the order they came in,
so devices may settle differently from that index on, and the match may stall there (KIT.md § Open); the devices
themselves hold no more than the limits.

**The steps a device weighs at one index** are bounded by these limits, not by one of their own. For each step before
it, a device forms every choice of one held move per seat of the turn: the product of the moves each seat holds there,
at most 4 per seat, so at most 4⁸ = 65 536 with eight seats. Each is one step hash and one application of the rules
to its moves, and the kit forms them all; it does not avoid the product. Measured on a desktop, a device settling eight
seats that each hold four commitments at one index takes about 0.2 s once (3⁸: 15 ms; 2⁸: under 1 ms), and again only
when a further record at that index arrives, which the same limits bound. More than one move per seat takes each such
seat making several moves for one step: in an exchange, each of them is a double (pp-specs PL016) and the match ends
there; in an open turn of several seats, it takes a person on several devices out of touch, as above.
