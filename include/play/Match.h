#pragma once

// One match on one device (docs/KIT.md): the invitation, the acceptances, every move received, the log it settles on,
// the state, and what to send. The carrier hands it every record with the person who sent it, in any order and as
// often as they come; every device that holds the same records settles on the same log and state.

#include "common/Error.h"
#include "play/Hash.h"
#include "play/RandomSource.h"
#include "play/Record.h"
#include "play/Rules.h"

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
  /** A new match this device's player (`self`, one of `players`) invites to: its invitation goes in the outbox. The
   *  start secret comes from `random`. */
  static Roe<Match> invite(std::shared_ptr<const Rules> rules, std::vector<PlayerId> players, PlayerId self,
                           Bytes options, RandomSource& random);
  /** A match from an invitation the carrier brought from `from`, held by this device's player `self`. An error when
   *  the bytes are not an invitation, `from` is not its inviter, or `rules` are not the game and version it names. */
  static Roe<Match> open(std::span<const uint8_t> invitation, const PlayerId& from, std::shared_ptr<const Rules> rules,
                         PlayerId self);

  /** The match again after this device restarted, from its invitation and the bytes `keep` gave (docs/KIT.md § What
   *  a product keeps); the carrier's records then come in as on any device. An error when the kept bytes do not
   *  decode, name another match or exceed their limits. */
  static Roe<Match> resume(std::span<const uint8_t> invitation, std::span<const uint8_t> kept,
                           std::shared_ptr<const Rules> rules, PlayerId self);

  /** What this device must keep to go on after a restart: bytes the product stores beside the match, on this device
   *  only, before anything in the outbox goes to the carrier. As private as the secrets in them. */
  Bytes keep() const;

  /** A record the carrier brought from `from`. */
  Receipt receive(const PlayerId& from, std::span<const uint8_t> record);

  // This device's own moves, as its player's seat. Each is added at the head of the log and its bytes go in the
  // outbox; an error when it is not allowed now.
  Roe<void> accept(RandomSource& random); // a seat other than the inviter's
  Roe<void> play(std::span<const uint8_t> move);
  Roe<void> commit(std::span<const uint8_t> choice, RandomSource& random); // a sealed choice, or none for chance
  Roe<void> reveal();
  Roe<void> giveUp();
  Roe<void> offerDraw();
  Roe<void> acceptDraw();

  /** The records to hand to the carrier, oldest first; taking them empties the outbox. Store `keep()` first. */
  std::vector<Bytes> takeOutbox();
  /** Whether there are records to hand to the carrier. */
  bool hasOutbox() const { return !outbox_.empty(); }

  const MatchId& id() const { return id_; }
  const Invitation& invitation() const { return invitation_; }
  Seat self() const { return self_; }
  const Rules& rules() const { return *rules_; }
  /** What this device's seat has to do now. */
  Due due() const;
  /** Whether index 0 is on the log (every seat accepted and the inviter started). */
  bool started() const { return !log_.empty(); }
  /** The number of moves on the log. */
  size_t length() const { return log_.size(); }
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
    uint64_t begun = 0; // the index of its first move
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
  };
  enum class Fit : uint8_t { Yes, No, OutOfStep };

  Match(std::shared_ptr<const Rules> rules, Invitation invitation, MatchId id, PlayerId self);

  StateHash stateHash(uint64_t index, const Position& at) const;
  Turn turnAt(const Position& at) const;
  Fit fits(const Held& m, uint64_t index, const Position& at) const;
  Position apply(const Held& m, const Position& at) const;
  // Settles the log again from `index` (no further than its head): what stands before it is unchanged.
  void settleFrom(uint64_t index);
  // After a record at `index` arrived or was made: it can change the move picked at the index before it.
  void settleAround(uint64_t index) { settleFrom(index > 0 ? index - 1 : 0); }
  const Position& positionAt(uint64_t index) const { return positions_.at(index); }
  Receipt add(const PlayerId& from, Bytes bytes, Move move);
  Roe<void> make(Action action, Bytes payload);
  // Commits to `secret` and `choice` (again, for the secret at `again`, after its commit lost its index).
  Roe<void> commitWith(const Digest& secret, Bytes choice, std::optional<size_t> again);
  void resendLost();
  void startIfReady();
  const Acceptance* acceptanceFor(Seat seat, const Digest& hash) const;
  bool awaitsAcceptance(const Move& start) const;
  // A secret this device committed to, and the commit moves made from it (one that lost its index is made again).
  struct Secret {
    Digest secret;
    Bytes choice;
    std::set<MoveHash> commits;
  };
  // On the settled log's evidence (src/Keep.cpp): a secret revealed for good, a secret none of whose commits can
  // be on the log any more, either one finished with; a commit move that can no longer be on the log or made again.
  bool revealed(const Secret& s) const;
  bool deadCommit(const MoveHash& commit) const;
  bool anotherSeatAfter(uint64_t index) const;
  bool builtOnByAnother(uint64_t index) const;
  bool finished(const Secret& s) const;
  std::vector<MoveHash> ownStillMatter(const std::set<MoveHash>& hashes) const;

  std::shared_ptr<const Rules> rules_;
  Invitation invitation_;
  MatchId id_;
  PlayerId selfId_;
  Seat self_ = 0;
  // Acceptances held, by seat: their hash, the acceptance.
  std::map<Seat, std::map<Digest, Acceptance>> acceptances_;
  // Every move held, by index then hash.
  std::map<uint64_t, std::map<MoveHash, Held>> moves_;
  std::set<MoveHash> own_;          // moves this device made
  std::set<MoveHash> resent_;       // own moves already made again after losing their index
  std::vector<MoveHash> log_;       // the settled log
  std::vector<Position> positions_; // before each index of the log, and after it: one more than the log
  Position position_;               // after the log
  std::optional<MoveHash> outOfStep_;
  uint64_t outOfStepIndex_ = 0;
  std::optional<Digest> startSecret_; // this device's, as the inviter
  std::vector<Secret> secrets_;       // this device's commitments not finished with, never replaced
  std::vector<Bytes> outbox_;

  friend struct MatchProbe; // the tests' look inside (settling from index 0, to compare)
};

} // namespace pp::play
