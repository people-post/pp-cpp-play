#include "play/games/FourInARow.h"

namespace pp::play::games {
namespace {

constexpr int kCells = FourInARow::kColumns * FourInARow::kRows;
constexpr size_t kNext = kCells;
constexpr size_t kResult = kCells + 1;

int at(int column, int row) {
  return row * FourInARow::kColumns + column;
}

bool valid(std::span<const uint8_t> s) {
  if (s.size() != kCells + 2 || s[kNext] > 1 || s[kResult] > 3)
    return false;
  for (int i = 0; i < kCells; ++i) {
    if (s[static_cast<size_t>(i)] > 2)
      return false;
  }
  return true;
}

// Whether the piece just placed at (column, row) makes four of its kind in a line.
bool fourFrom(std::span<const uint8_t> s, int column, int row) {
  const uint8_t piece = s[static_cast<size_t>(at(column, row))];
  static constexpr int kDirections[4][2] = {{1, 0}, {0, 1}, {1, 1}, {1, -1}};
  for (const auto& d : kDirections) {
    int count = 1;
    for (int sign : {1, -1}) {
      for (int k = 1; k < 4; ++k) {
        const int c = column + sign * k * d[0], r = row + sign * k * d[1];
        if (c < 0 || c >= FourInARow::kColumns || r < 0 || r >= FourInARow::kRows)
          break;
        if (s[static_cast<size_t>(at(c, r))] != piece)
          break;
        ++count;
      }
    }
    if (count >= 4)
      return true;
  }
  return false;
}

} // namespace

Roe<Bytes> FourInARow::start(size_t players, std::span<const uint8_t> options, const Digest& chance) const {
  if (players != 2)
    return Error("four in a row is for two players");
  if (!options.empty())
    return Error("four in a row has no options");
  Bytes s(kCells + 2, 0);
  s[kNext] = chance[0] % 2;
  return s;
}

Turn FourInARow::turn(std::span<const uint8_t> s) const {
  if (!valid(s) || s[kResult] != 0)
    return {};
  return Turn{TurnKind::Open, {s[kNext]}};
}

Roe<Bytes> FourInARow::play(std::span<const uint8_t> s, Seat seat, std::span<const uint8_t> move) const {
  if (!valid(s) || s[kResult] != 0)
    return Error("the game is over");
  if (seat != s[kNext])
    return Error("not this seat's turn");
  if (move.size() != 1 || move[0] >= kColumns)
    return Error("a move is one column, 0 to 6");
  const int column = move[0];
  int row = 0;
  while (row < kRows && s[static_cast<size_t>(at(column, row))] != 0)
    ++row;
  if (row == kRows)
    return Error("the column is full");
  Bytes next(s.begin(), s.end());
  next[static_cast<size_t>(at(column, row))] = static_cast<uint8_t>(seat + 1);
  next[kNext] = static_cast<uint8_t>(1 - seat);
  if (fourFrom(next, column, row)) {
    next[kResult] = static_cast<uint8_t>(seat + 1);
  } else {
    bool full = true;
    for (int c = 0; c < kColumns; ++c)
      full = full && next[static_cast<size_t>(at(c, kRows - 1))] != 0;
    if (full)
      next[kResult] = 3;
  }
  return next;
}

std::optional<Outcome> FourInARow::outcome(std::span<const uint8_t> s) const {
  if (!valid(s) || s[kResult] == 0)
    return std::nullopt;
  if (s[kResult] == 3)
    return Outcome{Outcome::Kind::Drawn, {}};
  return Outcome{Outcome::Kind::Won, {static_cast<Seat>(s[kResult] - 1)}};
}

std::vector<Bytes> FourInARow::moves(std::span<const uint8_t> s, Seat seat) const {
  std::vector<Bytes> out;
  if (!valid(s) || s[kResult] != 0 || seat != s[kNext])
    return out;
  for (int c = 0; c < kColumns; ++c) {
    if (s[static_cast<size_t>(at(c, kRows - 1))] == 0)
      out.push_back(Bytes{static_cast<uint8_t>(c)});
  }
  return out;
}

} // namespace pp::play::games
