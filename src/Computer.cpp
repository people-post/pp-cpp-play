#include "play/Computer.h"

namespace pp::play {

Bytes Computer::pick(const Match& match) {
  const std::vector<Bytes> moves = match.rules().moves(match.state(), match.self());
  if (moves.empty())
    return {};
  uint8_t r[4];
  random_.fill(r);
  const uint32_t n = (uint32_t{r[0]} << 24) | (uint32_t{r[1]} << 16) | (uint32_t{r[2]} << 8) | r[3];
  return moves[n % moves.size()];
}

bool Computer::act(Match& match) {
  switch (match.due()) {
    case Due::Nothing:
    case Due::Barred: // the carrier takes nothing more of this person here: it waits
      return false;
    case Due::Accept:
      return static_cast<bool>(match.accept());
    case Due::Play: {
      const Bytes move = pick(match);
      return static_cast<bool>(move.empty() ? match.giveUp() : match.play(move));
    }
    case Due::Commit: {
      if (match.turn().kind == TurnKind::Chance)
        return static_cast<bool>(match.commit({}));
      const Bytes choice = pick(match);
      return static_cast<bool>(choice.empty() ? match.giveUp() : match.commit(choice));
    }
    case Due::Reveal:
      return static_cast<bool>(match.reveal());
    case Due::Stuck:
      // Its own secret is out of its reach: only giving up goes on, once the match has started.
      return match.started() && static_cast<bool>(match.giveUp());
  }
  return false;
}

} // namespace pp::play
