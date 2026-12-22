#pragma once

// Four in a row (pp-specs programs/play PL009): the kit's worked example and its own test. Two players drop their
// pieces into the columns of a board 7 wide and 6 high; a piece falls to the lowest empty cell; four of one player's
// in a row, across, up or along a diagonal, win; a full board with no four is a draw. Who starts comes from the start's
// chance. A move is one byte, the column (0 to 6). No options.
//
// The state (44 bytes): the 42 cells, row by row from the bottom (0 empty, 1 seat 0's, 2 seat 1's), the seat to move,
// and the result (0 going on, 1 seat 0 won, 2 seat 1 won, 3 drawn).

#include "play/Rules.h"

namespace pp::play::games {

class FourInARow final : public Rules {
public:
  static constexpr int kColumns = 7;
  static constexpr int kRows = 6;
  static constexpr std::string_view kGame = "four-in-a-row";
  static constexpr uint32_t kVersion = 1;

  std::string_view game() const override { return kGame; }
  uint32_t version() const override { return kVersion; }
  size_t maxStateBytes() const override { return kColumns * kRows + 2; }

  Roe<Bytes> start(size_t players, std::span<const uint8_t> options, const Digest& chance) const override;
  Turn turn(std::span<const uint8_t> state) const override;
  Roe<Bytes> play(std::span<const uint8_t> state, Seat seat, std::span<const uint8_t> move) const override;
  std::optional<Outcome> outcome(std::span<const uint8_t> state) const override;
  std::vector<Bytes> moves(std::span<const uint8_t> state, Seat seat) const override;
};

} // namespace pp::play::games
