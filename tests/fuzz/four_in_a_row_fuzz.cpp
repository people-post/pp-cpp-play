// Four in a row's rules (PL006, PL009). The first byte is the start's chance, every other byte a column (0 to 7; 7 is
// never one, so some moves are refused). Played twice from the same start, the moves give the same state byte for
// byte, and the state stays what the rules say it is: its size, one piece per move taken, and a turn exactly while
// the game goes on.

#include "play/games/FourInARow.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

namespace {

using pp::play::Bytes;
using pp::play::Digest;
using pp::play::games::FourInARow;

struct Played {
  Bytes state;
  size_t taken = 0;
};

Played playAll(const uint8_t* data, size_t size) {
  const FourInARow rules;
  Digest chance{};
  chance[0] = size > 0 ? data[0] : 0;
  auto start = rules.start(2, {}, chance);
  if (!start)
    std::abort();
  Played p{std::move(*start)};
  for (size_t i = 1; i < size; ++i) {
    const auto t = rules.turn(p.state);
    if (t.seats.empty())
      break;
    const uint8_t column = data[i] % 8;
    if (auto next = rules.play(p.state, t.seats[0], std::span(&column, 1))) {
      p.state = std::move(*next);
      ++p.taken;
    }
  }
  return p;
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  const FourInARow rules;
  const Played a = playAll(data, size), b = playAll(data, size);
  if (a.state != b.state || a.taken != b.taken || a.state.size() != rules.maxStateBytes())
    std::abort();
  size_t pieces = 0;
  for (size_t i = 0; i < FourInARow::kColumns * FourInARow::kRows; ++i)
    pieces += a.state[i] != 0;
  if (pieces != a.taken)
    std::abort();
  const auto turn = rules.turn(a.state);
  const bool ended = rules.outcome(a.state).has_value();
  if (ended != turn.seats.empty())
    std::abort();
  if (!ended && rules.moves(a.state, turn.seats[0]).empty())
    std::abort();
  return 0;
}
