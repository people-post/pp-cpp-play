// Four in a row's rules (PL009), and a whole match of it between two devices.

#include "play/games/FourInARow.h"
#include "table.h"

#include <gtest/gtest.h>

namespace pp::play {
namespace {

using games::FourInARow;
using testing::matchOf;

Digest startsWith(Seat seat) {
  Digest d{};
  d[0] = seat;
  return d;
}

// Plays columns in turn from a fresh board where seat 0 starts; the state after, or the first refusal.
Roe<Bytes> afterColumns(const std::vector<int>& columns) {
  FourInARow rules;
  auto s = rules.start(2, {}, startsWith(0));
  for (size_t i = 0; i < columns.size() && s; ++i) {
    const uint8_t column = static_cast<uint8_t>(columns[i]);
    s = rules.play(*s, static_cast<Seat>(i % 2), std::span(&column, 1));
  }
  return s;
}

std::optional<Outcome> outcomeAfter(const std::vector<int>& columns) {
  const auto s = afterColumns(columns);
  EXPECT_TRUE(s) << s.error().message;
  return s ? FourInARow().outcome(*s) : std::nullopt;
}

const Outcome kSeat0Won{Outcome::Kind::Won, {0}};
const Outcome kSeat1Won{Outcome::Kind::Won, {1}};

TEST(FourInARow, FourAcrossUpAndAlongEitherDiagonalWin) {
  EXPECT_EQ(outcomeAfter({0, 0, 1, 1, 2, 2, 3}), kSeat0Won); // across the bottom
  EXPECT_EQ(outcomeAfter({0, 1, 0, 1, 0, 1, 0}), kSeat0Won); // up a column
  // Up and to the right: seat 0 at (0,0), (1,1), (2,2), (3,3).
  EXPECT_EQ(outcomeAfter({0, 1, 1, 2, 2, 3, 2, 3, 3, 6, 3}), kSeat0Won);
  // Up and to the left: seat 0 at (3,0), (2,1), (1,2), (0,3).
  EXPECT_EQ(outcomeAfter({3, 2, 2, 1, 1, 0, 1, 0, 0, 6, 0}), kSeat0Won);
  // Seat 1 wins too: across the second row, (0,1) to (3,1); seat 0 never has four in the bottom row.
  EXPECT_EQ(outcomeAfter({0, 0, 1, 1, 2, 2, 4, 3, 6}), std::nullopt);
  EXPECT_EQ(outcomeAfter({0, 0, 1, 1, 2, 2, 4, 3, 6, 3}), kSeat1Won);
}

TEST(FourInARow, AFullBoardWithNoFourIsADraw) {
  const std::vector<int> draw = {3, 3, 0, 2, 5, 4, 5, 6, 4, 2, 2, 3, 3, 5, 5, 2, 2, 4, 3, 3, 1,
                                 1, 2, 1, 5, 5, 0, 4, 0, 4, 4, 6, 6, 6, 6, 0, 1, 0, 6, 0, 1, 1};
  std::vector<int> almost(draw.begin(), draw.end() - 1);
  EXPECT_EQ(outcomeAfter(almost), std::nullopt);
  EXPECT_EQ(outcomeAfter(draw), (Outcome{Outcome::Kind::Drawn, {}}));
}

TEST(FourInARow, WhatTheRulesRefuse) {
  FourInARow rules;
  EXPECT_FALSE(rules.start(3, {}, startsWith(0))) << "two players";
  const uint8_t option = 1;
  EXPECT_FALSE(rules.start(2, std::span(&option, 1), startsWith(0))) << "no options";
  const auto s = *rules.start(2, {}, startsWith(1));
  EXPECT_EQ(rules.turn(s), (Turn{TurnKind::Open, {1}})) << "who starts comes from the chance";
  const uint8_t three = 3, seven = 7;
  EXPECT_FALSE(rules.play(s, 0, std::span(&three, 1))) << "not seat 0's turn";
  EXPECT_FALSE(rules.play(s, 1, std::span(&seven, 1))) << "no column 7";
  EXPECT_FALSE(rules.play(s, 1, {})) << "a move is one byte";
  EXPECT_FALSE(afterColumns({0, 0, 0, 0, 0, 0, 0})) << "a full column";
  EXPECT_FALSE(afterColumns({0, 0, 1, 1, 2, 2, 3, 4})) << "nothing after the end";
}

TEST(FourInARow, TheMovesAreTheColumnsWithRoom) {
  FourInARow rules;
  const auto s = *afterColumns({0, 0, 0, 0, 0, 0});
  EXPECT_EQ(rules.moves(s, 0).size(), 6u);
  EXPECT_TRUE(rules.moves(s, 1).empty()) << "not seat 1's turn";
}

TEST(FourInARow, AWholeMatchBetweenTwoDevices) {
  testing::Table t = testing::aStartedMatch(std::make_shared<FourInARow>());
  // Whoever is to move takes the leftmost column with room: one column fills, then the next, until someone has four.
  for (int i = 0; i < 42 && !matchOf(t, 0).outcome(); ++i) {
    const Seat next = matchOf(t, 0).turn().seats.at(0);
    Match& mover = matchOf(t, matchOf(t, 0).self() == next ? 0 : 1);
    const auto moves = FourInARow().moves(mover.state(), next);
    ASSERT_FALSE(moves.empty());
    ASSERT_TRUE(mover.play(moves.front()));
    t.deliver();
  }
  ASSERT_TRUE(matchOf(t, 0).outcome());
  EXPECT_EQ(matchOf(t, 0).outcome(), matchOf(t, 1).outcome());
  EXPECT_EQ(matchOf(t, 0).state(), matchOf(t, 1).state());
}

} // namespace
} // namespace pp::play
