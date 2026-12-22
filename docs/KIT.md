# How the kit holds a match

What every player's device does with a match's records, so that all of them hold the same log and the same state
(pp-specs `programs/play` PL004–PL007). The bytes are in [FORMAT.md](FORMAT.md); this is what is done with them.

## The parts

| Part | Header | What |
|------|--------|------|
| A match | `play/Match.h` | One match on one device: the invitation, the acceptances, every move received, the log it settles on, the state, and what to send |
| The rules | `play/Rules.h` | A game, as a set of pure functions (PL006) |
| The random source | `play/RandomSource.h` | A port: the bytes of every secret this device commits to |
| The carrier | `play/Carrier.h` | A port: sends this device's records to the match's players and keeps them; gives back a match's kept records with the person who sent each. A product binds it; `play/InMemory.h` is a list in memory |
| A computer player | `play/Computer.h` | Makes whatever its seat has to do (`Match::due`), from the moves the rules list |

A match takes records with their sender from the carrier (`receive`) in any order, as often as they come, and makes
this device's own moves (`play`, `commit`, `reveal`, `giveUp`, `offerDraw`, `acceptDraw`). Everything a match makes
for the others to see goes into its outbox; `exchange` hands it to the carrier and the carrier's kept records back.
`Match::due` says what this device's seat has to do now: accept, play, commit, reveal, or nothing.

## Before the first move

- **The invitation** names the game, its rules version and options, the players in seat order, and the inviter's
  start commitment. A device without those rules cannot hold the match (PL006).
- **The invitation** counts only when the carrier says it comes from the inviter's person.
- **An acceptance** is held when the carrier says it comes from its seat's person.
- **Index 0** is the inviter's start, made once every other seat has accepted: its start secret and the hashes of the
  acceptances it answers, one per other seat, in seat order. Those are the acceptances that count: the chain fixes
  them, so no one can swap in another after seeing the inviter's secret. An inviter holding two from one seat (its
  person accepted on two devices) chooses which to name; this kit names the one with the lower hash, and no one else
  checks it (FORMAT.md); an acceptance that arrives after index 0 is
  refused. Who starts is `SHA-256("pp-play-chance-v1" ‖ match ‖ u64 0 ‖ secrets in seat order)`, and the game's first
  state is made from it, the number of players and the options. The state at index 0 is no bytes.

## The log

A match keeps every move it has received or made, and settles the log from them each time something arrives, the
same way on every device, whatever order they came in:

1. Start at index 0 with the state before it.
2. Among the moves at this index that **fit**, pick one: a move that a fitting move **of another seat** at the next
   index builds on stands; if none is built on, or more than one, the one with the lowest hash.
3. Apply it, and go on at the next index. Stop at the first index with no fitting move, or at the end of the match.

A move **fits** at an index when:

- it names this match and this index, and its `previous` is the hash of the move picked at the index before (the
  match's id at index 0);
- its seat is the person the carrier said sent it;
- its `state` is the hash of the state this device holds there; a move that differs only in that is **out of step**
  (below);
- what it does is allowed now: the rules let its seat play, or it is that seat's commit or reveal in an exchange, or
  giving up, offering or accepting a draw (below).

A move that does not fit where it claims to be is not part of the log and nothing built on it fits; the match
reports it. A move whose `previous` names a move this device has not received yet is held until it arrives.

**Moving twice at one index.** A move of this device's own that was not picked at the log's latest index is made again
at the next, if it still fits there: a player's two devices, or two seats moving at once in an exchange, resolve this
way without anyone choosing. A move that lost an earlier index (records that came out of order settled more on top of
it first) is not made again: it may no longer be what the player meant, and `Match::due` asks for a move again. A
lost move is tried again once: if it cannot be made then (it no longer fits, or the outbox is full because a product
that takes the outbox itself let 64 records wait), `Match::due` asks the player instead.

**When a move is final.** Until a move of another seat that fits builds on a move, its author can replace it only with
a move of its own at the same index whose hash is lower: that is the tie rule, not a take-back the kit offers, and
there is no acknowledgement record.

**Known gap (pp-specs PL005, not decided yet).** Being built on does not yet make a move final. When one seat has two
fitting moves at an index (a person's two devices, which a product may make commit at once for a chance exchange) and
another seat builds on the higher-hash one, a later move of that seat built on the lower-hash one (a device that was
offline, or on purpose) makes both built on, and the lower hash stands: the log from that index is replaced, however
far the match had gone. A test keeps this behaviour in sight (`tests/resume_test.cpp`,
`KnownBehaviourALateSecondBuildOnTheLowerOfTwoMovesRewindsTheLog`) until the rule changes.

**What a match holds.** Every move received is held, but within limits ([FORMAT.md](FORMAT.md) § Limits): only from
its seat's person, not too far past the log, and a few per seat at one index. When something arrives the log is settled
again from the index before the one it changed (a move at an index can change which move stands at the one before
it, by the tie rule), not from index 0; the result is the same as settling from index 0, which the tests check.

**Out of step.** A move that would fit but for its state hash means the players' devices computed different states
from the same log: a fault in the rules or the kit, not a bad move. It is not on the log, and nothing built on it is;
the match reports it (`Match::outOfStep`). Another move at that index that fits may still be picked.

## Turns

The rules say who may move now, and how:

| Turn | Who | What |
|------|-----|------|
| open | the seats the rules name | one of them plays a move the rules accept |
| sealed | every seat named | each commits to its choice, then, once all have committed, each reveals it; the choices are applied in seat order |
| chance | every seat named | each commits to a secret, then reveals it; the value is the hash of the secrets in seat order, given to the rules |

A commitment binds a seat's secret and choice to the match and to the index where the exchange began (its bytes are
in [FORMAT.md](FORMAT.md) § Values made from secrets); a reveal carries the secret and the choice, and fits only if it
matches the commitment. A commit that loses the exchange's first index to a move outside the exchange (a draw offer)
finds the exchange beginning later: it is made again from the same secret and choice, for the index where it now
begins. A reveal comes only after every seat in the
exchange has committed. A seat that does not reveal has not moved: the match waits.

## Draws and giving up

These are moves too: each takes the next index, and contends for it with any other move there by the rule above.

- **Giving up** may be made by any seat at any index after the start, whoever is to move: it is the only way on when
  another seat will not reveal (PL007). What a seat's giving up does to the match is the rules' to say; when they say
  nothing, the match ends. The rules have no way to say it yet, so today it always ends: the outcome is "gave up" and
  names the seat that gave up, and no one else wins, however many seats play. (A game for more than two that lets the
  others play on would get a rules function for it, added when such a game exists; a match always ends under the rules
  version it started with.)
- **Offering a draw** may be made by any seat at any index after the start, whoever is to move, when no offer stands.
  It stands until a move that plays, commits or reveals, by anyone: playing on declines it.
- **Accepting a draw** may be made by any seat but the one that offered, while the offer stands. The match ends drawn
  once every other seat has accepted.

## The end

The match ends when the rules say the state has ended (with the seats that won, or a draw), when a seat gives up, or
when a draw is agreed. Nothing fits after the end.

## What a product keeps

Two things, each in its own place:

- **The records**, through the carrier: every device of every player rebuilds the match by receiving them all again.
- **What this device must keep to go on** (`Match::keep`): bytes the product stores beside the match, on this device
  only. They hold what no record carries:
  - the inviter's start secret, until index 0 is on the log;
  - each secret this device committed to and is not finished with (below): the secret, the choice, and the commit
    moves made from it;
  - the hashes of this device's own moves at the log's latest index, and of those already made again after losing it
    (so a restarted device makes a lost move again exactly as it would have; an own move at an earlier index can no
    longer be made again, so it is not kept);
  - the outbox: records made but not yet handed to the carrier.

  So they stay small whatever the match's length: the secrets still in play, a few hashes, and the outbox.

  They are as private as the secrets in them: the product keeps them like a key, and never sends them.

**Restarting.** `Match::resume(invitation, kept, rules, self)` opens the match again from the invitation and the kept
bytes; the carrier's records then come in as on any device (`exchange`), and the match settles to where it was. A
product exchanges before it lets the player move: until the records are in, the match does not know where it is.
(A move made earlier does no harm to the secrets, which are never replaced, but it is made against a position the
others may have moved on from.)

**Nothing leaves the outbox before the kept bytes that describe it are stored.** A match makes moves of its own
while it receives (the start at index 0, a move made again, a commitment made again for a later exchange), so the
product cannot store "before each move" itself. `exchange(match, carrier, store)` takes the product's store, a
function given the kept bytes, and calls it before every round that sends anything; a product that takes the outbox
itself (`takeOutbox`) follows the same rule: `keep()`, store, then send. Then, for every move whoever's call made
it: a device that dies after storing and before sending sends the same records again when it resumes (the carrier
gives them more than once anyway); a device that dies before storing has made no move anyone saw. **A store can
fail**: the store answers whether it stored, and when it did not, `exchange` sends nothing more, leaves the outbox as
it is for the next exchange, and returns the error.

**Secrets are a list, never replaced, and dropped only on the log's evidence.** A reveal finds its secret by the
commitment on the log, so nothing ties a secret to an index, and a second commitment never overwrites the first. A
secret goes when the settled log shows for good that it is finished with, in one of two ways:

- **used**: this device's reveal of it is on the log, its exchange has ended, and a move of another seat stands after
  it;
- **unusable**: every commit made from it lost its index for good: it is not to be made again, and the move picked at
  its index is built on by a fitting move of another seat and has the lower hash, so no record still to come can put
  the commit there (a build on it would only tie, and the lower hash stands). Another device of the same person
  committing for the seat in that exchange does this; so does a commit made again that no longer fits. A lost commit
  with the lower hash is kept: a later build on it would make it stand (the known gap above).

Nothing else drops a secret: a commit made again that does not fit where the match now is (on resume, or after the
log moved on) keeps its secret while the log may still change. And a reveal that loses its index is made again from
its own record, so it needs no secret.

**An older copy of the kept bytes** (a product restoring a backup) still opens the match, which rebuilds from the
records as on any device. What the copy lacks is lost and nothing else: a secret committed after it is gone, and that
seat can then only give up; an own move made after it is no longer known as this device's, so it is not made again
if it loses its index. The match never makes a different move at an index another seat has built on.

**The kept bytes** are this device's own, not the format's: they never travel, and no other device reads them. They
start with a version byte (`1`), use the same binary profile as the records (FORMAT.md), and are refused whole when
they do not decode, name another match, or exceed their limits: 64 secrets with 1 to 8 commit moves each, 64 move
hashes of each kind, and an outbox of 64 records. Decoding them is a decoder of stored bytes, so it has a fuzz target.
A match never keeps more than that: it makes no move while 64 records wait in its outbox (the product hands them to
the carrier first), and no commitment while 64 secrets are in play.

**Only the device that committed can reveal.** A person's other device rebuilds the match from the records, but not
the secrets: it can play, offer and accept draws and give up, and in an exchange it waits for the device that
committed. Secrets are not copied to a person's other devices; that would need a record of its own and keys for it,
for a rare case, and waits for a real need.
