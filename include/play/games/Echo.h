#pragma once

// Echo (pp-specs programs/play PL015; a working name): rounds of three or more seats. A round:
//   - the setter writes one to three topics (an open move);
//   - the next seat, the picker, takes one of them or writes their own, and puts up three to seven different options
//     (an open move);
//   - every seat then seals at once: the picker the true option, the others a guess (a sealed turn of every seat);
//   - the reveals are played together, and the round scores: the picker one point when some but not all guessed
//     right, the setter one when the round used one of the setter's topics and the picker scored.
// The picker sets the next round. After the last round the most points win; all level is a draw.
//
// An ending, and a give-up, score the open round from the reveals held for it (Rules::ending, Rules::gaveUp): a
// guesser with no reveal counts as wrong; with no reveal of the picker every revealed guess counts as right and the
// picker scores nothing. Then the match ends on the points; after a give-up, the seat that gave up is not among the
// winners: of the other seats, those with the most points win, never a draw (pp-specs PL015).
//
// Options: none (one round per seat) or one byte, the number of rounds (1 to 64). Who sets first comes from the
// start's chance. Texts are bytes the rules do not read: 1 to 80 each, told apart byte for byte.
//
// Moves:
//   topics    u8 count (1-3), count x (u8 length, bytes)
//   options   u8 topic (the setter's 0-2, or 255 and then u8 length, bytes: the picker's own), u8 count (3-7),
//             count x (u8 length, bytes), all different
//   a choice  u8, below the number of options (sealed)
//
// The state: u8 players, rounds, round, setter, phase (0 topics, 1 options, 2 sealed, 3 over), topic (0-2 the
// setter's, 3 the picker's own), options, the seats whose choice is played this round (bits); 8 x u8 choices (0 where
// none); 8 x u8 points; then the topics (u8 count, each u8 length and bytes), the picker's own topic (u8 length and
// bytes, 0 for none) and the options (each u8 length and bytes; their count is above). What a phase has not reached
// yet is empty: no topics before phase 1, no options or own topic before phase 2, and none of them once over.

#include "play/Rules.h"

#include <optional>
#include <string_view>
#include <vector>

namespace pp::play::games {

class Echo final : public Rules {
public:
  static constexpr std::string_view kGame = "echo";
  static constexpr uint32_t kVersion = 1;
  static constexpr size_t kMinPlayers = 3;
  static constexpr size_t kMaxPlayers = 8;
  static constexpr size_t kTextBytes = 80;
  static constexpr uint8_t kOwnTopic = 255;

  // A round as a product shows it, read from a state.
  struct View {
    size_t players = 0;
    size_t rounds = 0;
    size_t round = 0; // from 0; equal to `rounds` once over
    Seat setter = 0;
    Seat picker = 0;
    uint8_t phase = 0;
    std::vector<Bytes> topics;
    std::optional<size_t> topic; // the setter's topic taken, or none for the picker's own
    Bytes ownTopic;
    std::vector<Bytes> options;
    std::vector<uint8_t> points;
  };
  /** The round in `state`, or nothing when it is not a state of this game. */
  static std::optional<View> view(std::span<const uint8_t> state);

  std::string_view game() const override { return kGame; }
  uint32_t version() const override { return kVersion; }
  size_t maxStateBytes() const override;

  Roe<Bytes> start(size_t players, std::span<const uint8_t> options, const Digest& chance) const override;
  Turn turn(std::span<const uint8_t> state) const override;
  Roe<Bytes> play(std::span<const uint8_t> state, Seat seat, std::span<const uint8_t> move) const override;
  std::optional<Outcome> outcome(std::span<const uint8_t> state) const override;
  std::optional<Outcome> ending(std::span<const uint8_t> state, std::span<const HeldMove> open) const override;
  std::optional<Outcome> gaveUp(std::span<const uint8_t> state, Seat seat,
                                std::span<const HeldMove> open) const override;
  std::vector<Bytes> moves(std::span<const uint8_t> state, Seat seat) const override;
};

} // namespace pp::play::games
