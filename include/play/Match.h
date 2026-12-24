#pragma once

// One match on one device (docs/KIT.md): the invitation, the acceptances, every move received, the log it settles on,
// the state, and what to send. The carrier hands it every record with the person who sent it, in any order and as
// often as they come; every device that holds the same records settles on the same log and state.

#include "common/Error.h"
#include "play/Hash.h"
#include "play/RandomSource.h"
#include "play/Record.h"
#include "play/Rules.h"
#include "play/Seed.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace pp::play {

/** What this device's seat has to do now. */
enum class Due : uint8_t {
  Nothing, // waiting for others, or the match has ended
  Accept,  // accept the invitation
  Play,    // play a move (an open turn)
  Commit,  // commit to a choice or a secret (a sealed or chance turn)
  Reveal,  // reveal it, now that every seat has committed
  Stuck,   // this seat waits on a secret of its own that this device's seed no longer opens (the account's key
           // changed, pp-specs PL010): after the start only giving up goes on; before it the match does not start
  Barred,  // the carrier takes no more records of this person in this match (pp-specs PL017 C7): it makes nothing more
           // and waits; the others end the match without this seat
};

/** What became of a record handed to a match. */
enum class Receipt : uint8_t {
  Taken,      // it is in the match: an acceptance held, or a move on the log
  Kept,       // a move kept but not on the log: another at its index was picked, or it follows a move not on the log
  Duplicate,  // already held
  Held,       // a move that follows one not received yet: it is kept and may join the log when that one comes
  Refused,    // not part of this match: badly formed, from the wrong person, or not allowed where it claims to be
  OutOfStep,  // a move that fits but for its state hash: the devices computed different states (docs/KIT.md)
  OtherMatch, // a record of another match
};

class Match final {
public:
  // Every match is held with the seed of this device's person (play/Seed.h): each of its secrets is derived from it.
  // A match is of two to eight seats (pp-specs PL014).

  /** A new match this device's player (`self`, one of `players`) invites to: its invitation goes in the outbox. The
   *  invitation's nonce comes from `random`, the only thing the kit draws. */
  static Roe<Match> invite(std::shared_ptr<const Rules> rules, std::vector<PlayerId> players, PlayerId self,
                           Bytes options, const Seed& seed, RandomSource& random);
  /** A match from an invitation the carrier brought from `from`, held by this device's player `self`. An error when
   *  the bytes are not an invitation, `from` is not its inviter, `rules` are not the game and version it names. */
  static Roe<Match> open(std::span<const uint8_t> invitation, const PlayerId& from, std::shared_ptr<const Rules> rules,
                         PlayerId self, const Seed& seed);

  /** The match again after this device restarted, from its invitation and the bytes `keep` gave (docs/KIT.md § What
   *  a product keeps); the carrier's records then come in as on any device. An error when the kept bytes do not
   *  decode, name another match or exceed their limits. */
  static Roe<Match> resume(std::span<const uint8_t> invitation, std::span<const uint8_t> kept,
                           std::shared_ptr<const Rules> rules, PlayerId self, const Seed& seed);

  /** What this device must keep to go on after a restart: bytes the product stores beside the match, on this device
   *  only, before anything in the outbox goes to the carrier. They hold no secret, but its sealed choices not yet
   *  revealed: as private as those. */
  Bytes keep() const;

  /** A record the carrier brought from `from`. */
  Receipt receive(const PlayerId& from, std::span<const uint8_t> record);

  // This device's own moves, as its player's seat. Each is added at the head of the log and its bytes go in the
  // outbox; an error when it is not allowed now.
  Roe<void> accept(); // a seat other than the inviter's
  Roe<void> play(std::span<const uint8_t> move);
  Roe<void> commit(std::span<const uint8_t> choice); // a sealed choice, or none for chance
  Roe<void> reveal();
  Roe<void> giveUp();
  // Ends the match at the step open now, which a seat does not complete (pp-specs PL014, docs/KIT.md § Ending a
  // match): a match of three or more; it ends once a second seat ends there, unless every seat plays on.
  Roe<void> end();
  Roe<void> offerDraw();
  Roe<void> acceptDraw();

  /** The records to hand to the carrier, oldest first; taking them empties the outbox. Store `keep()` first. */
  std::vector<Bytes> takeOutbox();
  /** Whether there are records to hand to the carrier. */
  bool hasOutbox() const { return !outbox_.empty(); }
  /** Records the carrier did not take now, oldest first: back at the front of the outbox, for the next exchange. */
  void putBack(std::vector<Bytes> records);
  /** The carrier will never take another record of this person in this match (pp-specs PL017 C7): the outbox is
   *  dropped and the match makes nothing more on this device; it still receives. Not kept across a restart: the carrier
   *  says it again. */
  void bar();
  bool barred() const { return barred_; }

  const MatchId& id() const { return id_; }
  const Invitation& invitation() const { return invitation_; }
  Seat self() const { return self_; }
  const Rules& rules() const { return *rules_; }
  /** What this device's seat has to do now. */
  Due due() const;
  /** Whether index 0 is on the log (every seat accepted and the inviter started). */
  bool started() const { return !log_.empty(); }
  /** The number of steps on the log (a step of one per move, where every turn names one seat), where an ending
   *  stopped it if one did. */
  size_t length() const { return stop_ ? *stop_ : log_.size(); }
  /** The game's state (empty before the start). */
  const Bytes& state() const { return position_.state; }
  /** Who may move now (no seats before the start and after the end). */
  Turn turn() const;
  /** How the match ended, or nothing while it goes on. */
  const std::optional<Outcome>& outcome() const { return position_.outcome; }
  /** The seat whose draw offer stands, if one does. */
  std::optional<Seat> drawOffer() const { return position_.drawOffer; }
  /** The first move that fitted but for its state hash, if any: the log stops before it (docs/KIT.md). */
  const std::optional<MoveHash>& outOfStep() const { return outOfStep_; }

  Match(Match&&) = default;
  Match& operator=(Match&&) = default;

private:
  struct Held {
    Bytes bytes;
    Move move;
    std::set<PlayerId> senders;
  };
  struct Exchange {
    uint64_t begun = 0; // the index of its step of commitments
    std::map<Seat, Digest> commitments;
    std::map<Seat, std::pair<Digest, Bytes>> revealed; // secret, choice
  };
  // What holds at a place in the log.
  struct Position {
    Bytes state;
    std::optional<Exchange> exchange;
    std::optional<Seat> drawOffer;
    std::set<Seat> drawAccepted;
    std::optional<Outcome> outcome;
    // How far the log has come: its steps of the turn, the start included, and each seat's indices taken outside the
    // turn (pp-specs PL017, amended 2026-12-24; docs/FORMAT.md § Limits).
    uint64_t turnSteps = 0;
    std::map<Seat, uint64_t> aside;
    uint64_t asideOf(Seat seat) const {
      const auto it = aside.find(seat);
      return it == aside.end() ? 0 : it->second;
    }
  };
  enum class Fit : uint8_t { Yes, No, OutOfStep };
  // A step of the log: its hash, and its moves' hashes in seat order (docs/KIT.md § The log).
  struct Step {
    MoveHash hash;
    std::vector<MoveHash> moves;
  };
  // A complete step the held moves make at an index: its moves in seat order, and its hash.
  struct Candidate {
    std::vector<const Held*> moves;
    std::vector<MoveHash> hashes;
    MoveHash hash;
  };
  // The complete steps at `index` after the step `previous`, in the position `at`; the first held move there that
  // fits but for its state hash, if any, in `outOfStep`.
  std::vector<Candidate> completeSteps(uint64_t index, const MoveHash& previous, const Position& at,
                                       std::optional<MoveHash>* outOfStep) const;
  Position applyStep(const Candidate& step, const Position& at) const;
  // Whether a held move of `seat` fits in the step now open at the head of the log.
  bool movedInOpenStep(Seat seat) const;
  // The hash of the step at index `i - 1` that a move at `i` names, or the match's id at 0.
  MoveHash previousAt(uint64_t i) const { return i == 0 ? MoveHash{id_.bytes} : log_.at(i - 1).hash; }
  bool onLog(const MoveHash& move) const;
  // Walking back from the step `step` at `index` to the step it names: Found puts that one's hash in `out`; NotHeld:
  // no move of it is held; Unclear: the moves held there do not tell which (several different `previous`).
  enum class Back : uint8_t { Found, NotHeld, Unclear };
  Back previousOfStep(uint64_t index, const MoveHash& step, MoveHash* out) const;

  Match(std::shared_ptr<const Rules> rules, Invitation invitation, MatchId id, PlayerId self, const Seed& seed);

  StateHash stateHash(uint64_t index, const Position& at) const;
  Turn turnAt(const Position& at) const;
  Fit fits(const Held& m, uint64_t index, const Position& at) const;
  // One move's effect on the position, in a step being applied in seat order (`base`: the position before the step).
  Position apply(const Held& m, const Position& at, const Position& base) const;
  // Settles the log again from `index` (no further than its head): what stands before it is unchanged.
  void settleFrom(uint64_t index);
  // After settling: the lowest standing ending stops the match (its length in `stop_`, its position in `position_`).
  void stopAtEnding();
  // PL016: seats with two different commitments at `c` after the log's step before; a stop there if one stands.
  std::set<Seat> doublers(uint64_t c) const;
  bool stopAtDouble(uint64_t c);
  // A give-up that ended the match, scored by the rules (Rules::gaveUp).
  void scoreGiveUp();
  // The turn's moves held at `k` after the log's step before it, one per seat (the lower hash), as the rules are
  // handed them.
  std::vector<HeldMove> heldFor(uint64_t k) const;
  // The seats with a move in a complete step on any branch above the log's step at `k`.
  std::set<Seat> seatsAbove(uint64_t k) const;
  // The weight of each of `steps`, the complete steps at `index` after `at` (docs/KIT.md § The log): the most changes
  // of seat along a branch of held, complete steps that starts with it, each step's moves read in seat order.
  std::vector<uint64_t> weights(const std::vector<Candidate>& steps, uint64_t index, const Position& at) const;
  // Where a move held at `index` after `previous` can change the log from: the index of the first move off the log on
  // its way back to it (the fork it hangs from); the log's length when that way meets a move not held.
  uint64_t changesFrom(uint64_t index, MoveHash previous) const;
  const Position& positionAt(uint64_t index) const { return positions_.at(index); }
  Receipt add(const PlayerId& from, Bytes bytes, Move move);
  Roe<void> make(Action action, Bytes payload);
  // Commits to `choice` in the exchange as the log has it now (again, after the commit `lost` lost its index).
  Roe<void> commitWith(Bytes choice, std::optional<MoveHash> lost);
  // The payload of this seat's reveal in the exchange now open, if this device's seed opens its commitment there.
  std::optional<Bytes> revealPayload() const;
  // PL016: whether this device's seed is the one its seat started the match with.
  bool seedIsTheSeats() const;
  // Whether this device made the commit of this seat that stands in the exchange now open.
  bool madeTheCommitHere() const;
  void resendLost();
  void startIfReady();
  Roe<void> mayMake() const;
  Digest ownStartSecret() const { return startSecret(seed_, invitation_.nonce); }
  const Acceptance* acceptanceFor(Seat seat, const Digest& hash) const;
  bool awaitsAcceptance(const Move& start) const;
  // A sealed choice this device committed to, and the commit moves made from it with their index (one that lost its
  // index is made again). Its secrets are derived again whenever they are needed: none is kept.
  struct Sealed {
    Bytes choice;
    std::map<MoveHash, uint64_t> commits;
  };
  // Where this device revealed in an exchange: the index the exchange began at, the step before it and the step of
  // commitments. A device reveals in an exchange only on the step of commitments it first revealed on (docs/KIT.md
  // § The log, known limit): on another, made of the same seat's second commitment, it is stuck.
  struct RevealedOn {
    uint64_t begun = 0;
    MoveHash before;
    MoveHash step;
  };
  bool revealedOnAnotherStep() const;
  // On the settled log's evidence (src/Keep.cpp): a sealed choice this device is done with; where it revealed, once
  // that exchange stands past its step of reveals.
  bool finished(const Sealed& s) const;
  bool finished(const RevealedOn& r) const;
  bool anotherSeatAfter(uint64_t index) const;
  std::vector<MoveHash> ownStillMatter(const std::set<MoveHash>& hashes) const;

  std::shared_ptr<const Rules> rules_;
  Invitation invitation_;
  MatchId id_;
  Seed seed_;
  PlayerId selfId_;
  Seat self_ = 0;
  // Acceptances held, by seat: their hash, the acceptance.
  std::map<Seat, std::map<Digest, Acceptance>> acceptances_;
  // Every move held, by index then hash.
  std::map<uint64_t, std::map<MoveHash, Held>> moves_;
  std::set<MoveHash> own_;          // moves this device made
  std::set<MoveHash> resent_;       // own moves already made again after losing their index
  std::vector<Step> log_;           // the settled log
  std::vector<Position> positions_; // before each index of the log, and after it: one more than the log
  Position position_;               // after the log, or where an ending stopped it
  std::optional<uint64_t> stop_;    // the log's length where an ending stopped it
  std::optional<MoveHash> outOfStep_;
  uint64_t outOfStepIndex_ = 0;
  std::vector<Sealed> sealed_; // this device's sealed choices not finished with
  std::vector<RevealedOn> revealedOn_;
  std::vector<Bytes> outbox_;
  bool barred_ = false;

  friend struct MatchProbe; // the tests' look inside (settling from index 0, to compare)
};

} // namespace pp::play
