// Commit and reveal (PL007; docs/KIT.md § Turns): sealed choices made at once, and chance no seat can choose. Both
// seats commit, then both reveal; commitments that land on one index settle by the tie rule and the one that lost is
// made again at the next; a reveal before every commitment, or one that does not match, does not fit; a seat that
// does not reveal leaves the other only giving up.

#include "play/Match.h"
#include "table.h"

#include <gtest/gtest.h>

#include <algorithm>

namespace pp::play {
namespace {

using testing::kAlice;
using testing::kBob;
using testing::matchOf;
using testing::Table;

// High card: both seats pick 0 to 9 at once; the higher wins the round (a tie, no one); two rounds won win the game.
// state: round choices (seat 0, seat 1; 10 = none yet), points (seat 0, seat 1)
class HighCard : public Rules {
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
class HighRoll : public Rules {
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

TEST(Exchange, BothSeatsCommitThenRevealAndTheChoicesArePlayedTogether) {
  Table t = testing::aStartedMatch(std::make_shared<HighCard>());
  testing::Counting random{50};
  const uint8_t seven = 7, three = 3;
  ASSERT_TRUE(matchOf(t, 0).commit(std::span(&seven, 1), random));
  t.deliver();
  // Alice may not reveal before Bob has committed.
  EXPECT_FALSE(matchOf(t, 0).reveal());
  ASSERT_TRUE(matchOf(t, 1).commit(std::span(&three, 1), random));
  t.deliver();
  ASSERT_TRUE(matchOf(t, 0).reveal());
  t.deliver();
  // One revealed, the round is not yet played.
  EXPECT_EQ(matchOf(t, 1).state(), (Bytes{10, 10, 0, 0}));
  ASSERT_TRUE(matchOf(t, 1).reveal());
  t.deliver();
  for (size_t i = 0; i < 2; ++i)
    EXPECT_EQ(matchOf(t, i).state(), (Bytes{10, 10, 1, 0})) << "device " << i;
}

TEST(Exchange, CommitmentsMadeAtOnceSettleAndTheOneThatLostIsMadeAgain) {
  Table t = testing::aStartedMatch(std::make_shared<HighCard>());
  testing::Counting random{60};
  const uint8_t nine = 9, two = 2;
  // Both commit before either has seen the other's: both at one index.
  ASSERT_TRUE(matchOf(t, 0).commit(std::span(&nine, 1), random));
  ASSERT_TRUE(matchOf(t, 1).commit(std::span(&two, 1), random));
  t.deliver();
  // The commitment that lost was made again at the next index: both are in, and both can reveal.
  ASSERT_TRUE(matchOf(t, 0).reveal());
  ASSERT_TRUE(matchOf(t, 1).reveal());
  t.deliver();
  for (size_t i = 0; i < 2; ++i) {
    EXPECT_EQ(matchOf(t, i).state(), (Bytes{10, 10, 1, 0})) << "device " << i;
    EXPECT_EQ(matchOf(t, i).length(), matchOf(t, 0).length());
  }
}

TEST(Exchange, ACommitThatLostTheExchangesFirstIndexToADrawOfferIsMadeAgainForTheExchangeAsItBegins) {
  // Alice commits as the exchange's first move while Bob offers a draw at the same index, and the offer wins it (the
  // lower hash; a secret is found that makes it so). Alice's commit is made again at the next index, where the
  // exchange now begins: a commitment names that index, so it is made again for it, not copied.
  const uint8_t seven = 7, three = 3;
  for (uint8_t seed = 1;; ++seed) {
    ASSERT_LT(seed, 64) << "no secret found that loses to the draw offer";
    Table t = testing::aStartedMatch(std::make_shared<HighCard>());
    testing::Counting random{seed};
    ASSERT_TRUE(matchOf(t, 0).commit(std::span(&seven, 1), random));
    ASSERT_TRUE(matchOf(t, 1).offerDraw());
    const Bytes commit = matchOf(t, 0).takeOutbox().front();
    const Bytes offer = matchOf(t, 1).takeOutbox().front();
    if (!(moveHashOf(offer) < moveHashOf(commit)))
      continue;
    matchOf(t, 0).receive(kBob, offer);
    matchOf(t, 1).receive(kAlice, commit);
    t.deliver();
    // The offer stands at the index; Alice's commit follows it and declines it.
    for (size_t i = 0; i < 2; ++i)
      EXPECT_FALSE(matchOf(t, i).drawOffer()) << "device " << i;
    testing::Counting bobRandom{200};
    ASSERT_TRUE(matchOf(t, 1).commit(std::span(&three, 1), bobRandom));
    t.deliver();
    ASSERT_TRUE(matchOf(t, 0).reveal());
    ASSERT_TRUE(matchOf(t, 1).reveal());
    t.deliver();
    for (size_t i = 0; i < 2; ++i)
      EXPECT_EQ(matchOf(t, i).state(), (Bytes{10, 10, 1, 0})) << "device " << i;
    return;
  }
}

TEST(Exchange, AWholeSealedGameEndsTheSameEverywhere) {
  Table t = testing::aStartedMatch(std::make_shared<HighCard>());
  testing::Counting random{70};
  const uint8_t alice[] = {5, 9}, bob[] = {4, 1};
  for (int round = 0; round < 2; ++round) {
    ASSERT_TRUE(matchOf(t, 1).commit(std::span(&bob[round], 1), random));
    ASSERT_TRUE(matchOf(t, 0).commit(std::span(&alice[round], 1), random));
    t.deliver();
    ASSERT_TRUE(matchOf(t, 1).reveal());
    ASSERT_TRUE(matchOf(t, 0).reveal());
    t.deliver();
  }
  for (size_t i = 0; i < 2; ++i) {
    ASSERT_TRUE(matchOf(t, i).outcome());
    EXPECT_EQ(*matchOf(t, i).outcome(), (Outcome{Outcome::Kind::Won, {0}}));
  }
}

TEST(Exchange, ARevealThatDoesNotMatchItsCommitmentDoesNotFit) {
  Table t = testing::aStartedMatch(std::make_shared<HighCard>());
  testing::Counting random{80};
  const uint8_t six = 6, one = 1;
  ASSERT_TRUE(matchOf(t, 0).commit(std::span(&six, 1), random));
  ASSERT_TRUE(matchOf(t, 1).commit(std::span(&one, 1), random));
  t.deliver();
  ASSERT_TRUE(matchOf(t, 0).reveal());
  const Bytes honest = matchOf(t, 0).takeOutbox().front();
  // The same reveal with another choice (a 9 in place of the 6 committed to): not the commitment.
  Move changed = std::get<Move>(*decode(honest));
  changed.payload.back() = 9;
  EXPECT_EQ(matchOf(t, 1).receive(kAlice, *encode(changed)), Receipt::Refused);
  EXPECT_EQ(matchOf(t, 1).receive(kAlice, honest), Receipt::Taken);
}

TEST(Exchange, ChanceIsTheHashOfEverySeatsSecretAndTheSameEverywhere) {
  Table t = testing::aStartedMatch(std::make_shared<HighRoll>());
  testing::Counting random{90};
  ASSERT_TRUE(matchOf(t, 0).commit({}, random));
  t.deliver();
  ASSERT_TRUE(matchOf(t, 1).commit({}, random));
  t.deliver();
  ASSERT_TRUE(matchOf(t, 0).reveal());
  ASSERT_TRUE(matchOf(t, 1).reveal());
  t.deliver();
  ASSERT_TRUE(matchOf(t, 0).outcome());
  EXPECT_EQ(matchOf(t, 0).outcome(), matchOf(t, 1).outcome());
  // The value, worked out from the log: SHA-256("pp-play-chance-v1" ‖ match ‖ u64 exchange ‖ s0 ‖ s1).
  Digest s0{}, s1{};
  uint64_t exchange = 0;
  for (const auto& [from, bytes] : t.sent) {
    const auto r = decode(bytes);
    if (!std::holds_alternative<Move>(*r))
      continue;
    const Move& m = std::get<Move>(*r);
    if (m.action == Action::Commit && exchange == 0)
      exchange = m.index;
    if (m.action == Action::Reveal && m.index > 0)
      std::copy_n(m.payload.begin(), 32, (m.seat == 0 ? s0 : s1).begin());
  }
  uint8_t ex[8];
  for (int i = 0; i < 8; ++i)
    ex[i] = static_cast<uint8_t>(exchange >> (56 - 8 * i));
  Bytes secrets(s0.begin(), s0.end());
  secrets.insert(secrets.end(), s1.begin(), s1.end());
  const Digest value = labelledHash(label::kChance, {matchOf(t, 0).id().bytes, ex, secrets});
  EXPECT_EQ(matchOf(t, 0).outcome()->seats, std::vector<Seat>{static_cast<Seat>(value[0] % 2)});
}

TEST(Exchange, ASeatThatDoesNotRevealLeavesTheOtherOnlyGivingUp) {
  Table t = testing::aStartedMatch(std::make_shared<HighRoll>());
  testing::Counting random{40};
  ASSERT_TRUE(matchOf(t, 0).commit({}, random));
  ASSERT_TRUE(matchOf(t, 1).commit({}, random));
  t.deliver();
  ASSERT_TRUE(matchOf(t, 0).reveal());
  t.deliver();
  // Bob never reveals. Alice cannot move on but by giving up.
  EXPECT_FALSE(matchOf(t, 0).reveal());
  EXPECT_FALSE(matchOf(t, 0).outcome());
  ASSERT_TRUE(matchOf(t, 0).giveUp());
  t.deliver();
  EXPECT_EQ(*matchOf(t, 1).outcome(), (Outcome{Outcome::Kind::GaveUp, {0}}));
}

} // namespace
} // namespace pp::play
