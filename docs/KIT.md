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
it first) is not made again: it may no longer be what the player meant, and `Match::due` asks for a move again.

**When a move is final.** A move is final once a move of another seat that fits builds on it. Before that, its author
can replace it only with a move of its own at the same index whose hash is lower: that is the tie rule, not a take-back
the kit offers, and there is no acknowledgement record.

**What a match holds.** Every move received is held, but within limits ([FORMAT.md](FORMAT.md) § Limits): only from
its seat's person, not too far past the log, and a few per seat at one index. The log is settled again from index 0
each time something arrives, so a device rebuilding a match from n records does work that grows with n².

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
  another seat will not reveal (PL007). The match ends with that seat having given up. What giving up does when more than two
  seats play is not decided yet: for now it ends the match for everyone, and the result names who gave up. Do not
  read that as the rule for more than two.
- **Offering a draw** may be made by any seat at any index after the start, whoever is to move, when no offer stands.
  It stands until a move that plays, commits or reveals, by anyone: playing on declines it.
- **Accepting a draw** may be made by any seat but the one that offered, while the offer stands. The match ends drawn
  once every other seat has accepted.

## The end

The match ends when the rules say the state has ended (with the seats that won, or a draw), when a seat gives up, or
when a draw is agreed. Nothing fits after the end.

## What a product keeps

The records, through the carrier: a new device rebuilds the match by receiving them all again. The secrets this
device committed to: a match cannot reveal a secret it lost, and its seat can then only give up.

**Open (not built yet).** Only the device that committed can reveal: a person's other device rebuilds the match from
the records, but not the secret, and waits for the device that has it. And today a match does not survive its device
restarting between a commit and its reveal, nor an inviter's device restarting before index 0 (it holds the start
secret). The kit does not yet give what must be kept to go on, nor open a match again from it: that is the first
thing a product's restart needs from the kit, and nothing should be built that assumes it.
