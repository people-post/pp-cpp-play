#pragma once

// Small games the tests play: a sealed turn (high card), a chance turn (high roll), an open move then a chance turn
// (play then roll), and long matches (count to a hundred, chance rounds).

#include "play/Rules.h"

#include <optional>
#include <span>
#include <string_view>

namespace pp::play::testing {

// High card: both seats pick 0 to 9 at once; the higher wins the round (a tie, no one); two rounds won win the game.
// state: round choices (seat 0, seat 1; 10 = none yet), points (seat 0, seat 1)
class HighCard final : public Rules {
public:
  std::string_view game() const override { return "high-card"; }
  uint32_t version() const override { return 1; }
  size_t maxStateBytes() const override { return 4; }
  Roe<Bytes> start(size_t players, std::span<const uint8_t>, const Digest&) const override {
    if (players != 2)
      return Error("two players");
    return Bytes{10, 10, 0, 0};
  }
  Turn turn(std::span<const uint8_t> s) const override {
    if (s[2] == 2 || s[3] == 2)
      return {};
    return Turn{TurnKind::Sealed, {0, 1}};
  }
  Roe<Bytes> play(std::span<const uint8_t> s, Seat seat, std::span<const uint8_t> move) const override {
    if (seat > 1 || move.size() != 1 || move[0] > 9 || s[seat] != 10)
      return Error("not allowed");
    Bytes next(s.begin(), s.end());
    next[seat] = move[0];
    if (next[0] != 10 && next[1] != 10) {
      if (next[0] > next[1])
        ++next[2];
      if (next[1] > next[0])
        ++next[3];
      next[0] = next[1] = 10;
    }
    return next;
  }
  std::optional<Outcome> outcome(std::span<const uint8_t> s) const override {
    if (s[2] == 2)
      return Outcome{Outcome::Kind::Won, {0}};
    if (s[3] == 2)
      return Outcome{Outcome::Kind::Won, {1}};
    return std::nullopt;
  }
};

// High roll: a chance turn; the value's first byte, even or odd, says who wins.
class HighRoll final : public Rules {
public:
  std::string_view game() const override { return "high-roll"; }
  uint32_t version() const override { return 1; }
  size_t maxStateBytes() const override { return 1; }
  Roe<Bytes> start(size_t, std::span<const uint8_t>, const Digest&) const override { return Bytes{0}; }
  Turn turn(std::span<const uint8_t> s) const override {
    if (s[0] != 0)
      return {};
    return Turn{TurnKind::Chance, {0, 1}};
  }
  Roe<Bytes> play(std::span<const uint8_t>, Seat, std::span<const uint8_t>) const override { return Error("none"); }
  Roe<Bytes> chance(std::span<const uint8_t>, const Digest& value) const override {
    return Bytes{static_cast<uint8_t>(1 + value[0] % 2)};
  }
  std::optional<Outcome> outcome(std::span<const uint8_t> s) const override {
    if (s[0] == 0)
      return std::nullopt;
    return Outcome{Outcome::Kind::Won, {static_cast<Seat>(s[0] - 1)}};
  }
};

// Play then roll: seat 0 plays 0 to 9 (an open turn, so its person's two devices can play two moves at one index),
// then both seats roll (a chance turn); the value's first byte, even or odd, says who wins.
// state: the move played (10 = none yet), the winner (0 = none yet, else 1 + seat)
class PlayThenRoll final : public Rules {
public:
  std::string_view game() const override { return "play-then-roll"; }
  uint32_t version() const override { return 1; }
  size_t maxStateBytes() const override { return 2; }
  Roe<Bytes> start(size_t players, std::span<const uint8_t>, const Digest&) const override {
    if (players != 2)
      return Error("two players");
    return Bytes{10, 0};
  }
  Turn turn(std::span<const uint8_t> s) const override {
    if (s[1] != 0)
      return {};
    if (s[0] == 10)
      return Turn{TurnKind::Open, {0}};
    return Turn{TurnKind::Chance, {0, 1}};
  }
  Roe<Bytes> play(std::span<const uint8_t> s, Seat seat, std::span<const uint8_t> move) const override {
    if (seat != 0 || s[0] != 10 || move.size() != 1 || move[0] > 9)
      return Error("not allowed");
    return Bytes{move[0], 0};
  }
  Roe<Bytes> chance(std::span<const uint8_t> s, const Digest& value) const override {
    return Bytes{s[0], static_cast<uint8_t>(1 + value[0] % 2)};
  }
  std::optional<Outcome> outcome(std::span<const uint8_t> s) const override {
    if (s[1] == 0)
      return std::nullopt;
    return Outcome{Outcome::Kind::Won, {static_cast<Seat>(s[1] - 1)}};
  }
};

// Count to a hundred: the seats take turns adding 1; whoever reaches 100 wins. Long enough for a log far past the
// limit of how far ahead a match holds moves. state: total, seat to move
class CountToAHundred final : public Rules {
public:
  std::string_view game() const override { return "count-to-a-hundred"; }
  uint32_t version() const override { return 1; }
  size_t maxStateBytes() const override { return 2; }
  Roe<Bytes> start(size_t players, std::span<const uint8_t> options, const Digest& chance) const override {
    if (players != 2 || !options.empty())
      return Error("two players, no options");
    return Bytes{0, static_cast<uint8_t>(chance[0] % 2)};
  }
  Turn turn(std::span<const uint8_t> s) const override {
    if (s[0] >= 100)
      return {};
    return Turn{TurnKind::Open, {s[1]}};
  }
  Roe<Bytes> play(std::span<const uint8_t> s, Seat seat, std::span<const uint8_t> move) const override {
    if (s[0] >= 100 || seat != s[1] || move.size() != 1 || move[0] != 1)
      return Error("not allowed");
    return Bytes{static_cast<uint8_t>(s[0] + 1), static_cast<uint8_t>(1 - seat)};
  }
  std::optional<Outcome> outcome(std::span<const uint8_t> s) const override {
    if (s[0] < 100)
      return std::nullopt;
    return Outcome{Outcome::Kind::Won, {static_cast<Seat>(1 - s[1])}};
  }
};

// Chance rounds: every round is a chance turn of both seats; the match is drawn after the hundredth.
// state: rounds played
class ChanceRounds final : public Rules {
public:
  std::string_view game() const override { return "chance-rounds"; }
  uint32_t version() const override { return 1; }
  size_t maxStateBytes() const override { return 1; }
  Roe<Bytes> start(size_t players, std::span<const uint8_t> options, const Digest&) const override {
    if (players != 2 || !options.empty())
      return Error("two players, no options");
    return Bytes{0};
  }
  Turn turn(std::span<const uint8_t> s) const override {
    if (s[0] >= 100)
      return {};
    return Turn{TurnKind::Chance, {0, 1}};
  }
  Roe<Bytes> play(std::span<const uint8_t>, Seat, std::span<const uint8_t>) const override { return Error("none"); }
  Roe<Bytes> chance(std::span<const uint8_t> s, const Digest&) const override {
    return Bytes{static_cast<uint8_t>(s[0] + 1)};
  }
  std::optional<Outcome> outcome(std::span<const uint8_t> s) const override {
    if (s[0] < 100)
      return std::nullopt;
    return Outcome{Outcome::Kind::Drawn, {}};
  }
};

} // namespace pp::play::testing
