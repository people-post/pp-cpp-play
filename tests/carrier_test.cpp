// What the kit asks of its carrier and does with its answers (pp-specs PL017): a record not taken now stays in the
// outbox; one never taken bars the match on this device; the list in memory takes at most the bound of one person in
// one match; a match is at most limit::kMatchIndices long.

#include "play/Carrier.h"
#include "play/InMemory.h"
#include "play/games/FourInARow.h"
#include "games.h"
#include "table.h"

#include <gtest/gtest.h>

namespace pp::play {
namespace {

using games::FourInARow;
using testing::kAlice;
using testing::kBob;

// A carrier in front of another that answers "not now" or "never" for the next records it is handed.
struct Refusing final : Carrier {
  Carrier& inner;
  Taken answer;
  int left;
  Refusing(Carrier& c, Taken a, int n) : inner(c), answer(a), left(n) {}
  Taken send(const MatchId& match, Bytes record) override {
    if (left > 0) {
      --left;
      return answer;
    }
    return inner.send(match, std::move(record));
  }
  std::vector<Carried> kept(const MatchId& match) const override { return inner.kept(match); }
};

struct Screen {
  std::shared_ptr<const Rules> rules = std::make_shared<FourInARow>();
  InMemoryTable table;
  std::unique_ptr<Carrier> aliceCarrier = table.carrierFor(kAlice), bobCarrier = table.carrierFor(kBob);
  std::optional<Match> alice, bob;

  Screen() {
    testing::Counting random{3};
    alice.emplace(std::move(*Match::invite(rules, {kAlice, kBob}, kAlice, {}, testing::seedOf(kAlice), random)));
    exchange(*alice, *aliceCarrier);
    const Carried invitation = aliceCarrier->kept(alice->id()).front();
    bob.emplace(std::move(*Match::open(invitation.record, invitation.from, rules, kBob, testing::seedOf(kBob))));
    EXPECT_TRUE(bob->accept());
    for (int round = 0; round < 3; ++round) {
      exchange(*bob, *bobCarrier);
      exchange(*alice, *aliceCarrier);
    }
  }
  Match& toMove() { return alice->due() == Due::Play ? *alice : *bob; }
};

TEST(Carrier, ARecordTakenNotNowStaysInTheOutboxForTheNextExchange) {
  Screen s;
  ASSERT_TRUE(s.alice->started());
  Match& mover = s.toMove();
  Carrier& own = &mover == &*s.alice ? *s.aliceCarrier : *s.bobCarrier;
  ASSERT_TRUE(mover.play(Bytes{3}));
  Refusing later(own, Taken::NotNow, 1);
  EXPECT_FALSE(exchange(mover, later, [](std::span<const uint8_t>) { return true; }));
  EXPECT_TRUE(mover.hasOutbox()) << "the move stays";
  EXPECT_NE(mover.due(), Due::Barred);
  EXPECT_TRUE(exchange(mover, later, [](std::span<const uint8_t>) { return true; }));
  EXPECT_FALSE(mover.hasOutbox());
  Match& other = &mover == &*s.alice ? *s.bob : *s.alice;
  exchange(other, &mover == &*s.alice ? *s.bobCarrier : *s.aliceCarrier);
  EXPECT_EQ(other.length(), mover.length()) << "the move reached the other device";
}

TEST(Carrier, ARecordNeverTakenBarsTheMatchOnThisDeviceAndItStillReceives) {
  Screen s;
  Match& mover = s.toMove();
  const bool aliceMoves = &mover == &*s.alice;
  Carrier& own = aliceMoves ? *s.aliceCarrier : *s.bobCarrier;
  const size_t before = mover.length();
  ASSERT_TRUE(mover.play(Bytes{3}));
  Refusing bound(own, Taken::Never, 1);
  EXPECT_FALSE(exchange(mover, bound, [](std::span<const uint8_t>) { return true; }));
  EXPECT_TRUE(mover.barred());
  EXPECT_FALSE(mover.hasOutbox()) << "what it could not send is dropped";
  EXPECT_EQ(mover.length(), before) << "and leaves the match: no one else holds it";
  EXPECT_FALSE(mover.giveUp()) << "it makes nothing more";
  // The other device never saw the move; its seat waits, and what the others send still comes in.
  Match& other = aliceMoves ? *s.bob : *s.alice;
  Carrier& otherCarrier = aliceMoves ? *s.bobCarrier : *s.aliceCarrier;
  exchange(other, otherCarrier);
  EXPECT_EQ(other.length(), before);
  ASSERT_TRUE(other.giveUp());
  exchange(other, otherCarrier);
  EXPECT_FALSE(exchange(mover, own, [](std::span<const uint8_t>) { return true; })) << "it stays barred";
  EXPECT_TRUE(mover.outcome()) << "the other's give-up came in";
  EXPECT_EQ(mover.due(), Due::Nothing) << "an ended match is due nothing";
}

TEST(Carrier, TheListInMemoryTakesAtMostTheBoundOfOnePersonInAMatch) {
  static_assert(limit::kPerPerson == 4096);
  InMemoryTable table;
  auto alice = table.carrierFor(kAlice), bob = table.carrierFor(kBob);
  const MatchId match{};
  for (size_t i = 0; i < limit::kPerPerson; ++i)
    ASSERT_EQ(alice->send(match, Bytes{static_cast<uint8_t>(i >> 8), static_cast<uint8_t>(i)}), Taken::Yes);
  EXPECT_EQ(alice->send(match, Bytes{0xff, 0xff}), Taken::Never);
  EXPECT_EQ(alice->send(match, Bytes{0, 7}), Taken::Yes) << "a record already kept is taken as it is";
  EXPECT_EQ(alice->pastBound(match), std::vector<PlayerId>{kAlice});
  EXPECT_EQ(bob->send(match, Bytes{1}), Taken::Yes) << "the bound is per person";
  MatchId other{};
  other.bytes[0] = 1;
  EXPECT_EQ(alice->send(other, Bytes{0xff, 0xff}), Taken::Yes) << "and per match";
  EXPECT_TRUE(alice->pastBound(other).empty());
  EXPECT_EQ(alice->kept(match).size(), limit::kPerPerson + 1);
}

// A game with no end: each seat in turn counts one on.
class CountOnAndOn final : public Rules {
public:
  std::string_view game() const override { return "count-on-and-on"; }
  uint32_t version() const override { return 1; }
  size_t maxStateBytes() const override { return 3; }
  Roe<Bytes> start(size_t players, std::span<const uint8_t>, const Digest&) const override {
    if (players != 2)
      return Error("two players");
    return Bytes{0, 0, 0};
  }
  Turn turn(std::span<const uint8_t> s) const override { return Turn{TurnKind::Open, {s[2]}}; }
  Roe<Bytes> play(std::span<const uint8_t> s, Seat seat, std::span<const uint8_t> move) const override {
    if (seat != s[2] || move.size() != 1 || move[0] != 1)
      return Error("not allowed");
    const unsigned n = (unsigned{s[0]} << 8 | s[1]) + 1;
    return Bytes{static_cast<uint8_t>(n >> 8), static_cast<uint8_t>(n), static_cast<uint8_t>(1 - seat)};
  }
  std::optional<Outcome> outcome(std::span<const uint8_t>) const override { return std::nullopt; }
};

TEST(Carrier, AMatchIsAtMostTheLongestNumberOfIndices) {
  auto t = testing::aStartedMatch(std::make_shared<CountOnAndOn>());
  Match& a = testing::matchOf(t, 0);
  Match& b = testing::matchOf(t, 1);
  while (a.length() < limit::kMatchIndices) {
    Match& mover = a.due() == Due::Play ? a : b;
    ASSERT_TRUE(mover.play(Bytes{1})) << "at " << a.length();
    t.deliver();
  }
  EXPECT_EQ(b.length(), limit::kMatchIndices);
  Match& mover = a.due() == Due::Play ? a : b;
  EXPECT_FALSE(mover.play(Bytes{1})) << "no move at the longest";
  EXPECT_FALSE(mover.giveUp());
  // A move another device makes there is refused.
  Move late;
  late.match = a.id();
  late.index = limit::kMatchIndices;
  late.previous = t.sent.empty() ? MoveHash{} : moveHashOf(t.sent.back().second);
  late.seat = mover.self();
  late.action = Action::Play;
  late.payload = Bytes{1};
  const Match& other = &mover == &a ? b : a;
  EXPECT_EQ(const_cast<Match&>(other).receive(mover.self() == 0 ? kAlice : kBob, *encode(late)), Receipt::Refused);
}

TEST(Carrier, FourInARowEndsBeforeTheLongestMatch) {
  static_assert(FourInARow::kColumns * FourInARow::kRows + 1 < limit::kMatchIndices);
}

} // namespace
} // namespace pp::play
