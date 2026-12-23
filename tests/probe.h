#pragma once

// The tests' look inside a match (play/Match.h names it a friend): settling from index 0, to compare with what the
// match settled from the index a record changed, and the sealed choices it keeps. Used by the unit tests and the fuzz
// targets alike.

#include "play/Match.h"

namespace pp::play {

struct MatchProbe {
  static void settleFromZero(Match& m) { m.settleFrom(0); }
  static size_t sealedChoices(const Match& m) { return m.sealed_.size(); }
  static size_t revealedOn(const Match& m) {
    size_t n = 0;
    for (const auto& r : m.revealedOn_)
      n += m.finished(r) ? 0 : 1;
    return n;
  }
  static void forgetChoices(Match& m) { m.sealed_.clear(); }
  static MoveHash logAt(const Match& m, size_t index) { return m.log_.at(index).hash; }

  // Whether what the match holds now is what settling from index 0 gives (it is settled from index 0 after).
  static bool settlesAsFromZero(Match& m) {
    const auto length = m.length();
    const Bytes state = m.state();
    const auto outcome = m.outcome();
    const auto outOfStep = m.outOfStep();
    const auto drawOffer = m.drawOffer();
    settleFromZero(m);
    return m.length() == length && m.state() == state && m.outcome() == outcome && m.outOfStep() == outOfStep &&
           m.drawOffer() == drawOffer;
  }
};

} // namespace pp::play
