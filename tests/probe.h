#pragma once

// The tests' look inside a match (play/Match.h names it a friend): settling from index 0, to compare with what the
// match settled from the index a record changed, and the sealed choices it keeps. Used by the unit tests and the fuzz
// targets alike.

#include "play/Match.h"

#include <map>
#include <optional>
#include <set>
#include <vector>

namespace pp::play {

struct MatchProbe {
  static void settleFromZero(Match& m) { m.rebuild(); }
  static size_t sealedChoices(const Match& m) { return m.sealed_.size(); }
  static size_t revealedOn(const Match& m) {
    size_t n = 0;
    for (const auto& r : m.revealedOn_)
      n += m.finished(r) ? 0 : 1;
    return n;
  }
  static void forgetChoices(Match& m) { m.sealed_.clear(); }
  static MoveHash logAt(const Match& m, size_t index) { return m.log_.at(index).hash; }
  static std::vector<MoveHash> logMovesAt(const Match& m, size_t index) { return m.log_.at(index).moves; }
  // The length of the log as settled, past any stop.
  static size_t settled(const Match& m) { return m.log_.size(); }
  // Whether an ending of end moves stopped the match (not a double).
  static bool endedByEndMoves(const Match& m) { return m.stop_ && m.stopByEnding_ && m.outcome(); }
  // The seats with a move on the log (as settled, past any stop) from `index` on.
  static size_t seatsOnLogFrom(const Match& m, size_t index) {
    std::set<Seat> seats;
    for (size_t i = index; i < m.log_.size(); ++i)
      for (const MoveHash& h : m.log_[i].moves)
        seats.insert(m.moves_.at(i).at(h).move.seat);
    return seats.size();
  }
  // What a seat has taken outside the turn, counted along the steps the match settled on.
  static uint64_t asideOf(const Match& m, Seat seat) { return m.position_.asideOf(seat); }
  // The steps in the tree, and the steps applied (each a call into the rules) since the match was made.
  static size_t steps(const Match& m) { return m.nodes_.size(); }
  static uint64_t stepsApplied(const Match& m) { return m.stepsApplied_; }
  // Whether the tree holds the step `hash` at `index`; the hash of the step it is under, if it does.
  static bool holdsStep(const Match& m, uint64_t index, const MoveHash& hash) {
    return m.nodes_.contains({index, hash});
  }
  static std::optional<MoveHash> stepBefore(const Match& m, uint64_t index, const MoveHash& hash) {
    const auto it = m.nodes_.find({index, hash});
    if (it == m.nodes_.end() || !it->second.parent)
      return std::nullopt;
    return it->second.parent->parent ? it->second.parent->step.hash : MoveHash{m.id().bytes};
  }
  // The state hash a move above the step `hash` at `index` carries, if the tree holds that step.
  static std::optional<StateHash> stateHashAbove(const Match& m, uint64_t index, const MoveHash& hash) {
    const auto it = m.nodes_.find({index, hash});
    if (it == m.nodes_.end())
      return std::nullopt;
    return m.stateHash(index + 1, it->second.after);
  }
  // The steps of several moves hashed, formed or not.
  static uint64_t stepsTried(const Match& m) { return m.stepsTried_; }
  // A step the tree holds, for a test that makes records on any of them: its index, hash and moves, the state hash a
  // move above it carries, the exchange open after it, and whether the match has an outcome there.
  struct Step {
    uint64_t index = 0;
    MoveHash hash;
    std::vector<MoveHash> moves;
    StateHash above;
    std::optional<uint64_t> exchange; // the index of its step of commitments
    std::map<Seat, Digest> commitments;
    bool ended = false;
  };
  static Step stepOf(const Match& m, const Match::Node& n) {
    Step s{n.index,      n.step.hash, n.step.hashes,        m.stateHash(n.index + 1, n.after),
           std::nullopt, {},          bool(n.after.outcome)};
    if (n.after.exchange) {
      s.exchange = n.after.exchange->begun;
      s.commitments = n.after.exchange->commitments;
    }
    return s;
  }
  static std::vector<Step> heldSteps(const Match& m) {
    std::vector<Step> out;
    for (const auto& [key, n] : m.nodes_)
      out.push_back(stepOf(m, n));
    return out;
  }
  static std::optional<Step> lastOnLog(const Match& m) {
    if (m.logNodes_.empty() || !m.logNodes_.back()->parent)
      return std::nullopt;
    return stepOf(m, *m.logNodes_.back());
  }

  // Whether what the match holds now is what settling from index 0 gives (it is settled from index 0 after).
  static bool settlesAsFromZero(Match& m) {
    const auto length = m.length();
    const Bytes state = m.state();
    const auto outcome = m.outcome();
    const auto outOfStep = m.outOfStep();
    const auto drawOffer = m.drawOffer();
    const auto log = m.log_.size();
    const auto top = m.log_.empty() ? MoveHash{} : m.log_.back().hash;
    settleFromZero(m);
    return m.length() == length && m.state() == state && m.outcome() == outcome && m.outOfStep() == outOfStep &&
           m.drawOffer() == drawOffer && m.log_.size() == log && (log == 0 || m.log_.back().hash == top);
  }
};

} // namespace pp::play
