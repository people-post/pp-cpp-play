// Echo's rules (PL006, PL015). The first three bytes are the players (3 to 8), the rounds (1 to 64) and the start's
// chance; then each move is a byte choosing the seat among the turn's, a length and that many bytes. Played twice from
// the same start, the moves give the same state byte for byte; every state is one of the game's (it has a view and
// fits the game's size), it has a turn exactly while the game goes on, and an ending and a give-up score it at any
// point.

#include "play/games/Echo.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <vector>

namespace {

using pp::play::Bytes;
using pp::play::Digest;
using pp::play::HeldMove;
using pp::play::games::Echo;

struct Played {
  Bytes state;
  size_t taken = 0;
};

Played playAll(const uint8_t* data, size_t size) {
  const Echo rules;
  const size_t players = 3 + (size > 0 ? data[0] % 6 : 0);
  const uint8_t rounds = static_cast<uint8_t>(1 + (size > 1 ? data[1] % 64 : 0));
  Digest chance{};
  chance[0] = size > 2 ? data[2] : 0;
  auto start = rules.start(players, std::span(&rounds, 1), chance);
  if (!start)
    std::abort();
  Played p{std::move(*start)};
  for (size_t i = 3; i + 1 < size;) {
    const auto t = rules.turn(p.state);
    if (t.seats.empty())
      break;
    const auto seat = t.seats[data[i] % t.seats.size()];
    const size_t n = data[i + 1];
    i += 2;
    if (n > size - i)
      break;
    if (auto next = rules.play(p.state, seat, std::span(data + i, n))) {
      p.state = std::move(*next);
      ++p.taken;
    }
    i += n;
  }
  return p;
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  const Echo rules;
  const Played a = playAll(data, size), b = playAll(data, size);
  if (a.state != b.state || a.taken != b.taken || a.state.size() > rules.maxStateBytes())
    std::abort();
  if (!Echo::view(a.state))
    std::abort();
  const auto turn = rules.turn(a.state);
  const bool ended = rules.outcome(a.state).has_value();
  if (ended != turn.seats.empty())
    std::abort();
  const std::vector<HeldMove> none;
  if (!rules.ending(a.state, none) || !rules.gaveUp(a.state, 0, none))
    std::abort();
  return 0;
}
