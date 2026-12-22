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
| `start` | 32 bytes | the inviter's commitment for who starts: `SHA-256("pp-play-start-v1" ‖ secret)` |

**The match's id** is `SHA-256("pp-play-match-v1" ‖ invitation)`, over the invitation record as it travels. The
inviter's secret is 32 random bytes, so two invitations never share an id. The carrier must say the invitation comes
from the inviter's person.

### Acceptance (`kind` 2)

| Field | Type | |
|-------|------|---|
| `match` | 32 bytes | the match's id |
| `seat` | `u8` | the accepting seat: below the number of players, not the inviter's |
| `secret` | 32 bytes | the accepter's start secret, 32 random bytes, in the clear |

The carrier must say the acceptance comes from that seat's person. An acceptance is not withdrawn.

**An acceptance's hash** is `SHA-256("pp-play-accept-v1" ‖ acceptance)`, over the acceptance record as it travels.
The acceptances that count are the ones the move at index 0 names (below): until it is made, the inviter holding two
from one seat names the one with the lower hash; after it, another acceptance from that seat is refused.

### Move (`kind` 3)

| Field | Type | |
|-------|------|---|
| `match` | 32 bytes | the match's id |
| `index` | `u64` | its place in the log, from 0 |
| `previous` | 32 bytes | the hash of the move at `index − 1`; at index 0, the match's id |
| `seat` | `u8` | the seat that makes it, below the number of players |
| `state` | 32 bytes | the hash of the state it is made in (below) |
| `action` | `u8` | `1` play, `2` commit, `3` reveal, `4` give up, `5` offer a draw, `6` accept a draw |
| `payload` | byte string | by action, below; up to 1024 bytes |

| Action | Payload |
|--------|---------|
| play | the game's encoding of the move (the game sets a smaller limit if it wants) |
| commit | 32 bytes: the commitment (below) |
| reveal | 32 bytes of secret, then the sealed payload (up to 992 bytes; none for chance alone) |
| give up, offer a draw, accept a draw | empty |

**A move's hash** is `SHA-256("pp-play-move-v1" ‖ move)`, over the move record as it travels.

**The move at index 0** is the inviter's start, made once every other seat has accepted: action reveal, and its payload
is the inviter's start secret, then the hashes of the acceptances it answers, one per other seat, in seat order
(32 bytes each). It fits only if the secret matches the invitation's `start` and each hash is that of an acceptance
of that seat received with that seat's person as its sender. So the chain fixes which acceptances count.
When the inviter holds two acceptances of one seat (its person accepted on two devices), which it names is the
inviter's choice: this kit names the one with the lower hash, but a receiver may not hold both and does not check it.
It can only cost the person who accepted twice, and only in who starts.

## Values made from secrets

| Value | |
|-------|---|
| who starts | `SHA-256("pp-play-chance-v1" ‖ match ‖ u64 0 ‖ s₀ ‖ s₁ ‖ …)`: every seat's start secret, in seat order (the inviter's from index 0, the others' from the acceptances index 0 names); the game's first state is made from it |
| a commitment | `SHA-256("pp-play-commit-v1" ‖ match ‖ u64 exchange ‖ u8 seat ‖ secret ‖ sealed payload)`, where `exchange` is the index of the exchange's first move |
| chance in a match | `SHA-256("pp-play-chance-v1" ‖ match ‖ u64 exchange ‖ s₀ ‖ s₁ ‖ …)`: the revealed secrets of the seats in that exchange, in seat order |

Every value names its match and the place in the log where its exchange began, so no value can stand for another.
Every secret is 32 random bytes, which the kit takes from the random source a product gives it; the kit draws none of
its own.

## The state hash

`SHA-256("pp-play-state-v1" ‖ u64 index ‖ the game's state encoding)`: the state after the moves before `index`,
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

What a device holds of a match besides its log is bounded too, so that no one can make it hold moves without end:

| What a match holds | Limit |
|--------------------|-------|
| who sends a move | only the person of the move's seat; a move from anyone else is refused |
| how far ahead | a move's `index` at most 64 past the log's length; one further is refused for now, and the carrier brings it again once the log has caught up |
| one seat at one index | 4 moves held (a person's devices, and a move made again after losing its index); a further different one is refused |
| acceptances of one seat | 4 held; a further different one is refused |

No honest seat comes near these. A seat that makes more than 4 moves at one index is misbehaving: which 4 a device
holds then depends on the order they came in, so devices may settle differently from that index on, and the match that
seat plays in may stall there; the devices themselves hold no more than the limits.
