# How the kit holds a match

What every player's device does with a match's records, so that all of them hold the same log and the same state
(pp-specs `programs/play` PL004–PL007, PL010–PL012, PL014–PL018). The bytes are in [FORMAT.md](FORMAT.md); this is
what is done with them.

## The parts

| Part | Header | What |
|------|--------|------|
| A match | `play/Match.h` | One match on one device: the invitation, the acceptances, every move received, the log it settles on, the state, and what to send |
| The rules | `play/Rules.h` | A game, as a set of pure functions (PL006) |
| The seed | `play/Seed.h` | The person's 32 secret bytes, handed in by the product: every secret of a match is derived from it |
| The random source | `play/RandomSource.h` | A port: an invitation's nonce, the one thing the kit draws |
| The carrier | `play/Carrier.h` | A port: sends this device's records to the match's players and keeps them; gives back a match's kept records with the person who sent each. A product binds it; `play/InMemory.h` is a list in memory |
| A computer player | `play/Computer.h` | Makes whatever its seat has to do (`Match::due`), from the moves the rules list |

A match takes records with their sender from the carrier (`receive`) in any order, as often as they come, and makes
this device's own moves (`play`, `commit`, `reveal`, `giveUp`, `offerDraw`, `acceptDraw`). Everything a match makes
for the others to see goes into its outbox; `exchange` hands it to the carrier and the carrier's kept records back.
`Match::due` says what this device's seat has to do now: accept, play, commit, reveal, nothing, or that it is stuck
(§ A seed that no longer opens).

**The seed.** A match is invited to, opened and resumed with the seed of this device's person: 32 secret bytes, the
same on every device of the person, which the product derives from the account's own key material under a label used
for play alone, so nothing new is stored or carried between devices (pp-specs PL010). The match holds it in memory
while it is open; the kit never stores it, sends it, or puts it in what a device keeps. Every secret of the match is
derived from it ([FORMAT.md](FORMAT.md) § Secrets), so a person's devices at the same place make the same records.

## Before the first move

- **The invitation** names the game, its rules version and options, the players in seat order, the inviter's start
  commitment, and a nonce the inviting device drew. A device without those rules cannot hold the match (PL006).
- **Players.** Two to eight seats (pp-specs PL014): with steps, some seats together cannot rewind another's moves
  (§ The log).
- **The invitation** counts only when the carrier says it comes from the inviter's person.
- **An acceptance** is held when the carrier says it comes from its seat's person. Its secret is derived from the
  person's seed, so every device of the person makes the same acceptance.
- **Index 0** is the inviter's start, made once every other seat has accepted, by any device of the inviter's person:
  its start secret (derived from the nonce) and the hashes of the acceptances it answers, one per other seat, in seat
  order. Its devices make the same start. Those are the acceptances that count: the chain fixes them, so no one can
  swap in another after seeing the inviter's secret. An inviter holding two from one seat (they came from different
  seeds) chooses which to name; this kit names the one with the lower hash, and no one else checks it (FORMAT.md). An
  acceptance that arrives after index 0 is held like any record of its person, and counts only for a start that
  names it; two devices given the same records settle the same, whichever came first. Who starts is
  `SHA-256("pp-play-chance-v1" ‖ match ‖ u64 0 ‖ secrets in seat order)`, and the game's first state is made from it,
  the number of players and the options. The state at index 0 is no bytes.

## The log

A match keeps every move it has received or made, and settles the log from them each time something arrives, the
same way on every device, whatever order they came in. An index of the log holds a **step**: one move of each seat
the turn names, all made in the same state after the step before (pp-specs PL014; [FORMAT.md](FORMAT.md) § Move). A
move outside the turn (giving up, offering or accepting a draw) is a step of one, and so is every turn that names one
seat: a match of two taking turns has one move per index, as before steps.

1. Start at index 0 with the state before it.
2. Among the **complete** steps at this index, those the held moves that **fit** make, pick one: if one, it; if more,
   the one with the greatest **weight**, and of equal weights the one with the lowest hash; where an ending stands
   above one of them, the rule of § Ending a match, an ending in the pick, decides first.
3. Apply its moves in seat order, and go on at the next index. Stop at the first index with no complete step, at the
   end of the match, or at a standing ending (§ Ending a match).

A step is complete when it holds a fitting move of every seat its turn names. A step of one is formed from each move
that fits; a seat with two fitting moves there makes two complete steps, one with each. A step of several is formed from
each seat's lowest-hash move that fits, and from the moves a reveal at the next index lists (pp-specs PL018, PL019;
FORMAT.md § Move): a reveal carries the hashes of the moves of the step it names, so the device forms that step from
exactly those moves once it holds each of them, they fit after one step, and the reveal opens its own seat's commitment
among them, whatever order the records came in, and never searches for them. A reveal that lists a step it does not
stand on forms nothing; it is held and counted like any record. So every step the kit's reveals name is formed, and no
record another seat sends takes it away; a seat with more than one commitment there has doubled (§ The log, a second
commitment). The steps a device forms stay near the records held, one for each reveal at most, whatever a seat sends. A
state whose turn is open and names more than one seat ends the match drawn there, as a start the rules refuse does: no
game in this kit has such a turn. A move **fits** at an index when:

- it names this match and this index, and its `previous` is the hash of the step picked at the index before (the
  match's id at index 0);
- its seat is the person the carrier said sent it;
- its `state` is the hash of the state this device holds there; a move that differs only in that is **out of step**
  (below);
- what it does is allowed now: the rules let its seat play, or it is that seat's commit or reveal in an exchange, or
  giving up, offering or accepting a draw (below).

A move that does not fit where it claims to be is not part of the log and nothing built on it fits; the match
reports it. A move whose `previous` names a step this device does not hold complete yet is held until it is.

A step's **weight** is the most **changes of seat** along any branch of held, complete steps that starts with it, the
moves of each step read in seat order, the step before it included: each move after the one before it whose seat is
not that one's adds one (pp-specs PL011; the change into the step from the one it names counts since PL018). A seat
cannot add a change of seat alone: its own moves, a draw offer included, add none. So a branch the players played on
outweighs one late move, and the rule depends only on the moves held, not on the order they came in. The rule PL005
first accepted (a move built on by another seat stands) is its case of one step. Counting the change into a step makes
the weight a branch gives the fork below it count the same changes as the pick above that fork, so the log never goes
up a branch through a step its weight did not count. In a match of two it changes one pick: where a seat's move on its
own move (a draw offer, a give-up) and the other seat's answer compete at one index, the answer counts its change and
stands (below, moving twice at one index).

**What some seats can add without the others.** No step goes on without a seat its turn names, so a branch that
leaves out a seat's move grows only through steps whose turns do not name that seat: some seats together cannot
rewind another's moves past the next step that names it.

**Moving twice at one index.** A move of this device's own that was not picked at the log's latest index is made again
at the next, if it still fits there: a player's two devices resolve this way without anyone choosing, and so does a
seat whose own draw offer or give-up lost its index to the other seat's answer (a give-up fits at any index, so the
seat gives up one index later with the same outcome; the offer stands on the answer). A move that lost
an earlier index (records that came out of order settled more on top of it first) is not made again: it may no longer
be what the player meant, and `Match::due` asks for a move again. A lost move is tried again once: if it cannot be
made then (it no longer fits, or the outbox is full because a product that takes the outbox itself let 64 records
wait), `Match::due` asks the player instead.

**When a move is final.** Until a move of another seat that fits builds on a move, its author can replace it only with
a move of its own at the same index whose hash is lower: that is the tie rule, not a take-back the kit offers, and
there is no acknowledgement record. Once the other seat built on it, the author cannot: its own moves add no change
of seat to a branch the other seat did not build on.

**The window that stays** (pp-specs PL011, said plainly). Call the seat that made two moves at an index the forking
seat. Until it answers on the branch the other seat built on, the other seat decides between the two: it may pick
either, the one with the higher hash included, by building only on it; were it to build on both, the two weigh the
same and the lower hash stands. The window is one step long, it closes with that answer, and what is decided between
are two moves the forking seat made itself. A move the forking seat makes after its own (an offer, giving up) is no
answer: it adds no change of seat. Once the window is closed, neither seat goes back alone: the other seat cannot
switch to the move it did not build on (a branch both went on outweighs any move it adds alone to the other), and the
forking seat cannot switch between its two. If the other seat built on both, its two moves are a fork of its own, and
the same window applies to them, one index later and the other way round. With derived secrets the window opens only
when a person really moved on two devices at once.

**Known limit: the window in an exchange.** PL011's window, the other way round, lets a seat that made two moves
decide between them once the other seat built on both. For open moves that takes a person moving on two devices at
once; in an exchange a product's devices commit and reveal by themselves, so a seat that does not follow the kit can
have both of its moves answered without the other person doing anything. Two cases:

- **A second commitment: the seat's give-up** (pp-specs PL016; `tests/double_test.cpp`). All seats commit in
  one step, a secret is revealed once that step is complete, and a seat's secret is the same on every branch built on
  the step before. A seat that has seen the others' reveals commits again at the same index; the others' commitments
  make a second complete step with it. When that step has the lower hash the log goes over to it, and the devices that
  revealed are stuck there: a device reveals in an exchange only on the step of commitments it first revealed on, and
  remembers where across a restart (§ What a product keeps); a sealed choice is revealed only by the device that made
  it (`ASealedChoiceIsNotRevealedByASecondDeviceThatHoldsOnlyTheSecondStep`). Left so, the others could only end the
  match with none of their reveals, so any seat could void a round after seeing it; with a second device of the other
  person holding only the second step, a seat could set a chance outcome. So the two commitments end the match:
  - **The evidence** is two different commitments of one seat at index c, both naming the log's step c−1 and both
    fitting there. Nothing else is read.
  - **What it does.** It counts as that seat's give-up at the reveal index c+1, scored by `Rules::gaveUp` (§ Giving
    up); the match ends in every game. The log stops after c+1 if the moves held complete that step, else after c if
    it is complete, else after c−1. The rules are handed the others' reveals held at c+1, whichever of the steps of
    commitments they name (the others' commitments are the same bytes in both), or the others' commitments when the
    step at c is open; the moves of every seat that doubled there are left out. Where the step at c+1 is complete,
    nothing is handed and the state already holds every reveal in it, a doubler's included. An outcome the log
    already reached there stays.
  - **What it leaves to the rules.** A sealed choice is revealed only by the device that made it, so a doubler's
    changed choice never reaches a complete step of reveals: the others' devices that revealed are stuck on the first
    step. A chance secret is revealed by any device, so with a second device of the other person a doubler's chosen
    roll can complete the step of reveals and be in the state its give-up is scored on
    (`OnChanceADoublersChosenRollIsInTheStateItsGiveUpIsScoredOn`). Where giving up loses, it loses; a game with
    chance in play whose `Rules::gaveUp` scores on the points so far must not let the seat that gave up gain from the
    exchange it doubled in. Stopping before the reveals instead would open the opposite gain (roll honestly, see a
    bad roll, double, and the roll is gone), so the kit does not choose by where it stops.
  - **When it stands**, as an ending: unless every seat has a move above step c+1 on the branch the match settles on
    above the step at c−1 (§ Ending a match). Against an ending at c+1 the double is taken; otherwise the lowest index
    stops the match. Of seats doubling in one step, every one is named (`Outcome::Kind::GaveUp` with each of them,
    not scored by the rules): two seats cannot double together to leave a third with the give-up of one of them.
  - **What a device does not do.** It makes no second sealed commitment for a step (from the choices it keeps), and
    none when it holds its seat's commitment for that step from any device (another device's, or its own given back
    after a restore). It commits for chance by itself only on its seat's seed, the one the seat started the match with
    (the inviter's start commitment, or the acceptance the start names): a device on another seed after a change of
    the account's key is `Stuck`. So an honest double is left only to two devices of one person sealing different
    choices before either has heard of the other, and that ends the match as the person's give-up
    (`TwoDevicesOfAPersonSealingDifferentChoicesEndTheMatchAsItsGiveUp`).
- **Two open moves before a chance turn.** Each of the other person's devices answers the exchange on the branch it
  holds; the secrets differ by branch, so the seat cannot set an outcome, but it sees one on each and reveals on the one
  it likes: a choice among as many outcomes as devices answered. This one needs the other person on two devices at once,
  each holding a different one of the seat's two moves first
  (`ASeatWithTwoOpenMovesBeforeAChanceTurnChoosesBetweenTheirOutcomes`).

The second case is not proof of anything: two open moves at one index are what a person on two devices can make honestly. No
game in this kit has chance after the start, and the start is not exposed (a person's devices make one acceptance). It
is open in pp-specs, to decide before the format freezes.

A late second build on the lower-hash of two moves no longer replaces the log from that index, as it could under the
first rule (pp-specs PL005, found building this kit): `tests/resume_test.cpp`,
`ALateSecondBuildOnTheLowerOfTwoMovesNoLongerRewindsTheLog`.

**What a match holds** (pp-specs PL018). Every record the carrier gives it from its seat's person, whatever its
index, the log, or how many the seat has at that index, up to the carrier's bound of 4096 records of one person in a
match ([FORMAT.md](FORMAT.md) § Limits); nothing held is pushed out, so what another seat rests on stays held whatever
else arrives, and two devices given the same records hold the same. A move at index 512 or past it is refused for good;
so are records of a person past 4096, which a carrier that keeps its bound never gives.

**How it settles them.** The match keeps a tree of the complete steps it holds, each under the step its moves name,
from the start up. Each step keeps its weight, the step picked above it, the seats with a move on its settled branch
(the pick applied above it up to the first standing ending), the end moves made on it and whether an ending or a
double stands there, each worked out from the steps directly above it. A record is placed in the step it makes or
names; that step and each one below it down to the start are read again, the deepest first and without recursion,
so a long chain given newest first needs no deep stack; the log is the picks from the start up, applied again only
from the first index where it changed. So a record costs the steps below it and the steps of the rules it brings in,
not a settling of all that is held: seven seats of eight sending all they may as forks, 28,658 records, are held at
about one step of the rules each, and a seat sending 2047 commitments and as many reveals for one sealed round costs
a step tried for each commitment (`tests/flood_test.cpp`). The result is the same as settling
from index 0, which the tests and the fuzz targets check.

**Out of step.** A move that would fit but for its state hash means the players' devices computed different states
from the same log: a fault in the rules or the kit, not a bad move. It is not on the log, and nothing built on it is;
the match reports it (`Match::outOfStep`). Another move at that index that fits may still be picked.

## Turns

The rules say who may move now, and how:

| Turn | Who | What |
|------|-----|------|
| open | every seat named | one step: each plays a move the rules accept, applied in seat order |
| sealed | every seat named | two steps: each commits to its choice, then each reveals it; the choices are applied in seat order |
| chance | every seat named | two steps: each commits to a secret, then reveals it; the value is the hash of the secrets in seat order, given to the rules |

The seats of a step move at once, in any order, and none of them makes its move again because another moved first:
the kit as it was before steps chained such moves one per index, so seats that crossed forked (three seats answering
one sealed round took 24 records; as two steps they take 6).

A commitment binds a seat's secret and choice to the match and to the index of the exchange's step of commitments (its
bytes are in [FORMAT.md](FORMAT.md) § Values made from secrets); a reveal carries the secret and the choice, and fits
only if it matches the commitment. The secret is derived from the seed, the match, that index, the step before it, the
seat and the choice (FORMAT.md § Secrets): a person's devices make the same commitment for chance at the same place;
the secret differs across a fork before the exchange, so one revealed on a branch that lost is not the seat's secret
on the branch that stands; two different choices never share one. A commit that loses the exchange's step of
commitments to a move outside the exchange (a draw offer) finds the exchange beginning later: it is made again from
the same choice, with the secret for the index where it now begins. A reveal comes only in the step after the
commitments, so only once every seat in the exchange has committed. A seat that does not reveal has not moved: the
match waits, or the others end it (§ Ending a match).

## Draws and giving up

These are moves too, each a step of one: each takes the next index, and contends for it with any step there by the
rule above. One made while a step is open stands over it (that step is not complete), and the step's moves are made
again after it.

- **Giving up** may be made by any seat at any index after the start, whoever is to move: it is the only way on when
  another seat will not reveal (PL007), or when this seat's own secret is out of its reach (§ A seed that no longer
  opens). What a seat's giving up does to the match is the rules' to say; when they say nothing, the match ends
  (pp-specs PL012): the outcome is "gave up", names the seat that gave up, and no one wins. A game that says more
  overrides `Rules::gaveUp`, handed the state before the give-up and the moves held for the step it stood over, as an
  ending is (§ Ending a match), so a seat cannot dodge an ending's scoring by giving up instead. A rules function for
  playing on without that seat is added when a game needs one; a match ends under the rules version it began with, so
  adding it later breaks nothing. Until then every seat stays in the match to its end.
- **Offering a draw** may be made by any seat at any index after the start, whoever is to move, when no offer stands.
  It stands until a move that plays, commits or reveals, by anyone: playing on declines it. An offer and the
  acceptances it can draw that do not complete it take indices outside the turn, and they are counted against the
  seat that offers: one for the offer and one for each other seat but the last to accept, out of 16 a seat has in a
  match (FORMAT.md § Limits). So two seats offer 16 times each, three 8, eight 2; accepting is never refused for it.
  The count is along the steps the offer rests on: a fork counts on each branch apart, an offer that lost its index
  and was made again counts once (`tests/held_test.cpp`, `AnOfferMadeAgainAfterLosingItsIndexCountsOnce`), and the
  same offer made on two devices of a person is one record.
- **Accepting a draw** may be made by any seat but the one that offered, while the offer stands. The match ends drawn
  once every other seat has accepted.

## Ending a match

A step a seat does not complete may end the match (pp-specs PL014): `Match::end()` makes an end move (action `end`,
naming no seats) at the step open at the head of the log. It is not a move that competes at its index: end moves are
not weighed and add no changes of seat; an ending decides only whether a step it stands above is passed over at a
fork (below), and stops the log. A seat's devices make the same end move there, so a seat has one end move at an index
after a given step. An end move is held whatever the log is, like any record (pp-specs PL018), and counts once the
step it names is held and it fits in that step's state.

- **When an ending is complete.** End moves at one index, naming the same step, from at least two seats. The
  kit does not check that any seat was missing, so any two seats can end a match of more than two at its top; the rules
  cannot refuse an ending, only score it.
- **When it stands.** A complete ending at index k stands unless every seat still in the match has a move above the
  log's step at k on that step's **settled branch** (pp-specs PL018): the pick applied above it as at the top of the
  log, up to the first standing ending. A match comes back only when every seat in it has played on, on the branch
  the log then takes; a move on a branch no one else went on does not void an ending. One seat alone, the missing
  one included, never brings a match back.
- **An ending in the pick.** A step is ended when its settled branch holds a standing ending or double. At a fork
  with an ended step, the steps not ended on whose settled branch every seat has a move, the step included, are
  picked first, by weight and then hash; when there is none, the ended ones are, by weight and then hash. With no
  ended step at a fork, weight and hash pick as before. So a seat cannot step from under an ending by forking below
  it, even below its own offer the ending names (`tests/held_test.cpp`,
  `AnEndingOnTheSettledBranchStandsThroughTheSeatsOwnOfferInEveryOrder`), and one seat's end move can bring a match
  back only onto a branch every seat played on, where the first ending is void
  (`AnEndingCompletedOnTheHeavierBranchBringsTheMatchBackOnTheOneEverySeatPlayed`). The cost: two seats that end the
  match on a fork drop a step only some seats answered on the other side
  (`AnEndingOnAForkStandsOverABranchNotEverySeatPlayed`), which is the limit below, read across a fork.
- **Where the log stops.** After the log's step at k when the held moves complete one there (a late move included),
  else after the step before. Of several standing endings, the one at the lowest index stops the match. So a late
  move counts by itself, and nobody chooses anything after seeing it. A give-up at the ending's index is a step of one
  that completes it: the match ends as given up, in any order of arrival.
- **The limit.** An ending drops the steps above its index, each of which lacks a move of some seat still in the match:
  two or more seats together can drop steps above an index that only the others made, such as a later turn of one
  seat. A game whose turns of one seat can decide a result says how its rules score an ending.
- **What the rules are handed.** `Rules::ending` gets the state where the log stops and, when the step at the ending's
  index is not complete, the moves held for it after the log's last step, one per seat in seat order (the lower hash if
  a seat holds two), a late one included once it arrives; it says how the match ended. When a game says nothing, the
  outcome is `Outcome::Kind::Ended`, naming the seats the turn names with no move held for that step: like the hand-over
  it follows what is held, so a late move changes it. An ending above a complete step names no seat. Every device
  holding the same moves hands over the same ones (`tests/ending_test.cpp`).
- **Two seats.** One seat alone never ends a match this way: a match of two ends as it did (giving up, a draw agreed),
  and `Match::end()` and end moves are refused there.
  There is no clock: when the others end is theirs, and a product may nudge them.

## The end

The match ends when the rules say the state has ended (with the seats that won, or a draw), when a seat gives up, when
a draw is agreed, at a standing ending, or once the turn has had 376 steps, the start included (FORMAT.md § Limits),
scored there as an ending with no step open; every game's rules end a match before that. A move that ends a match
always has an index: what can take one without ending it, the turn's steps and every seat's 16 outside it, leaves one
for each seat's giving up within the 512 a match has, and an end move or a seat's two commitments take no index of
their own. Nothing fits after the end, but moves for the step an ending stopped at are
still held, since a late one there is handed to the rules.

## What a product keeps

Two things, each in its own place:

- **The records**, through the carrier: every device of every player rebuilds the match by receiving them all again.
- **What this device must keep to go on** (`Match::keep`): bytes the product stores beside the match, on this device
  only. They hold what no record carries and the seed cannot give again:
  - each sealed choice this device committed to and is not finished with (below), with the commit moves made from it
    and their index;
  - the hashes of this device's own moves at the log's latest index, and of those already made again after losing it
    (so a restarted device makes a lost move again exactly as it would have; an own move at an earlier index can no
    longer be made again, so it is not kept);
  - the outbox: records made but not yet handed to the carrier;
  - where it revealed in an exchange not finished with: the index the exchange began at, the step before it and the
    step of commitments, so that it reveals only there (§ The log, known limit).

  So they stay small whatever the match's length: the sealed choices still in play, a few hashes, and the outbox.
  They hold no secret: every secret is derived again from the seed. The sealed choices in them are as private as a
  choice not yet revealed: the product keeps them with the match and never sends them.

**Restarting.** `Match::resume(invitation, kept, rules, self, seed)` opens the match again from the invitation and the
kept bytes; the carrier's records then come in as on any device (`exchange`), and the match settles to where it was. A
product exchanges before it lets the player move: until the records are in, the match does not know where it is, and
a move made earlier is made against a position the others may have moved on from.

**Nothing leaves the outbox before the kept bytes that describe it are stored.** A match makes moves of its own
while it receives (the start at index 0, a move made again, a commitment made again for a later exchange), so the
product cannot store "before each move" itself. `exchange(match, carrier, store)` takes the product's store, a
function given the kept bytes, and calls it before every round that sends anything; a product that takes the outbox
itself (`takeOutbox`) follows the same rule: `keep()`, store, then send. Then, for every move whoever's call made
it: a device that dies after storing and before sending sends the same records again when it resumes (the carrier
gives them more than once anyway); a device that dies before storing has made no move anyone saw. **A store can
fail**: the store answers whether it stored, and when it did not, `exchange` sends nothing more, leaves the outbox as
it is for the next exchange, and returns the error. A record the carrier brings that is still in the outbox (the same
bytes another device of the person made, or this device's own from before a restart) is carried already, and leaves
the outbox unsent.

**What the carrier answers** (pp-specs PL017, which states each of the carrier's requirements with the case that
breaks it; `tests/requirements_test.cpp` plays each case against a carrier built to break it, and the same match with
the requirement met). `send` says whether it took the record. Taken, it is the carrier's to deliver and to give back, on this
device too, through a restart. **Not now** (a store full or locked) is a failed store: `exchange` puts that record and
the rest back in the outbox, oldest first, sends nothing more, and returns the error. **Never** is the carrier's bound
for this person in this match (4096 records, FORMAT.md § Limits): `exchange` takes the records still to send out of
the outbox and out of the match, since no one else holds them; the match is barred on this device (`Match::bar`,
`Due::Barred`), makes nothing more, still receives, and the others end it without the seat. It settles again from the
start: a move taken away takes weight from every fork below it, so its log is the one a device that never held the
records not taken settles to. It is not kept across a
restart: the carrier says it again. An honest device never gets there. A carrier also says which people it stopped
taking in a match (`Carrier::pastBound`): their seats are waited on as any seat not heard, and the product shows why.
The kit makes no end move by itself on it: one made on a signal could be completed by the flooding seat, at an index it
picked by when it flooded.

**Who reveals.** Any device of the person reveals a chance secret: it derives it again, so chance keeps nothing. A
sealed choice is revealed only by the device that made it, because the choice exists only there; another device of the
person waits for it (`Match::due` says nothing). That is the one exception to "any device of the person may move"
(pp-specs PL010).

**A sealed choice is kept until its exchange has ended,** on the settled log's evidence: an own reveal stands after
every commit made from it, in an exchange that has ended, with a move of another seat after it. Either that is the
choice's own reveal (used), or another device of the person revealed for the seat at a later place (the choice can no
longer be revealed). Or the match has ended. A commit not received back yet keeps its choice, and so does a commit
that lost its index while the log may still change.

**An older copy of the kept bytes** (a product restoring a backup) still opens the match, which rebuilds from the
records as on any device. What the copy lacks is lost and nothing else: a chance secret is derived again, so nothing of
chance is lost; a sealed choice committed after the copy is gone, and the device cannot tell its commit from another
device's of the person, so it waits, and the person can only give up; an own move made after the copy is no longer
known as this device's, so it is not made again if it loses its index. The match never makes a different move at an
index another seat has built on.

**A seed that no longer opens.** After a change of the account's key the product hands in the seed of the new key and
keeps no old key material for play. A match uses the seed it began with, so where this seat waits on a secret of its
own that the new seed does not open (a chance commitment of its seat on the log, a sealed choice this device made, or,
for the inviter, the start before index 0), `Match::due` says `Stuck`: after the start only giving up goes on; before
it the match does not start. The kit needs no word from the product for this: a secret it derives that no longer opens
its own commitment tells it. A match that needs no secret of the person's (all in the open, already started) goes on.

**The kept bytes** are this device's own, not the format's: they never travel, and no other device reads them. They
start with a version byte (`4`; the bytes of earlier releases are refused: `1` held secrets, `2` kept no reveals, and
`3`, kept by 0.6.0, is of a match whose reveals carry no list, which 0.7.0 does not continue), use the same binary
profile as the records (FORMAT.md), and are refused whole when they do not decode, name another match, or exceed
their limits: 64 sealed choices with 1 to 8 commit moves each, 64 move hashes of each kind, and an outbox of 64
records. Decoding them is a decoder of stored bytes, so it has a fuzz target. A match never keeps more than that: it
makes no move while 64 records wait in its outbox (the product hands them to the carrier first), and no sealed
commitment while 64 choices are in play.

## Open

- **Two open moves before a chance turn** (§ The log, known limit): a choice among the outcomes the other person's
  devices answered. Open in pp-specs, with which devices answer a chance turn by themselves; for the first game with
  chance in play. The first case, a second commitment, is the seat's give-up (pp-specs PL016).
- **Two seats of three outweigh the third's move.** In a ring of three, A plays, B and C answer. A makes another move
  at that index, B answers it, and A offers a draw that B accepts: each counts a change of seat, so A, B, A, B outweighs
  A, B, C, and C's move falls off the log (`tests/held_test.cpp`,
  `TwoSeatsOfThreeTakeBackTheThirdsMoveWithAnOfferAndAnAcceptance`). Any two seats can add changes of seat between them
  this way, without the third. Weighing only the turn's steps would close it but reopen PL011's window in a match of
  two (an offer of the other seat no longer closes it), so it is not done; a rule for it is to be decided in pp-specs.
- **The seed in memory** is plain bytes (`Seed`); it moves to pp-cpp-common's type for secret bytes, wiped when freed,
  once that exists.
