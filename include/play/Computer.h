#pragma once

// A computer player (pp-specs programs/play PL004: a person against the machine): it makes whatever its seat has to
// do in a match, choosing among the moves the rules list (Rules::moves) with bytes from its random source (its own
// choice of move; the match's secrets come from the seed it was opened with). It plays no better than chance; it needs
// no network, only a match and a carrier (play/InMemory.h).

#include "play/Match.h"

namespace pp::play {

class Computer final {
public:
  explicit Computer(RandomSource& random) : random_(random) {}
  /** Makes what `match`'s seat has to do now, if anything (Match::due); whether it did. A game that lists no moves
   *  leaves it giving up when it must play or choose. */
  bool act(Match& match);

private:
  Bytes pick(const Match& match);
  RandomSource& random_;
};

} // namespace pp::play
