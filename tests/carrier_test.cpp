// What the kit asks of its carrier and does with its answers (pp-specs PL017): a record not taken now stays in the
// outbox; one never taken bars the match on this device; the list in memory takes at most the bound of one person in
// one match; a match is at most limit::kMatchIndices long, and a move that ends it always has an index there.

#include "play/Carrier.h"
#include "play/InMemory.h"
#include "play/games/FourInARow.h"
#include "games.h"
#include "table.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <variant>
#include <vector>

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

// A game with no end, for 2 to 8 seats: each seat in turn counts one on.
class CountOnAndOn final : public Rules {
public:
  std::string_view game() const override { return "count-on-and-on"; }
  uint32_t version() const override { return 1; }
  size_t maxStateBytes() const override { return 4; }
  Roe<Bytes> start(size_t players, std::span<const uint8_t>, const Digest&) const override {
    if (players < limit::kMinPlayers || players > limit::kMaxPlayers)
      return Error("2 to 8 players");
    return Bytes{0, 0, 0, static_cast<uint8_t>(players)};
  }
  Turn turn(std::span<const uint8_t> s) const override { return Turn{TurnKind::Open, {s[2]}}; }
  Roe<Bytes> play(std::span<const uint8_t> s, Seat seat, std::span<const uint8_t> move) const override {
    if (seat != s[2] || move.size() != 1 || move[0] != 1)
      return Error("not allowed");
    const unsigned n = (unsigned{s[0]} << 8 | s[1]) + 1;
    return Bytes{static_cast<uint8_t>(n >> 8), static_cast<uint8_t>(n), static_cast<uint8_t>((seat + 1) % s[3]), s[3]};
  }
  std::optional<Outcome> outcome(std::span<const uint8_t>) const override { return std::nullopt; }
};

unsigned countOf(const Match& m) {
  return unsigned{m.state()[0]} << 8 | m.state()[1];
}

// A started match of `n` seats, one device each, every record handed to every device.
struct Seats {
  std::shared_ptr<const Rules> rules = std::make_shared<CountOnAndOn>();
  std::vector<PlayerId> people;
  std::vector<Match> seat;

  explicit Seats(size_t n) {
    for (size_t k = 0; k < n; ++k)
      people.push_back(PlayerId{"seat-" + std::to_string(k)});
    testing::Counting random{1};
    seat.push_back(std::move(*Match::invite(rules, people, people[0], {}, testing::seedOf(people[0]), random)));
    const Bytes invitation = seat[0].takeOutbox().front();
    for (size_t k = 1; k < n; ++k) {
      seat.push_back(std::move(*Match::open(invitation, people[0], rules, people[k], testing::seedOf(people[k]))));
      EXPECT_TRUE(seat[k].accept());
    }
    deliver();
    EXPECT_TRUE(seat[0].started());
  }
  void deliver() {
    for (bool more = true; more;) {
      more = false;
      for (size_t k = 0; k < seat.size(); ++k)
        for (Bytes& b : seat[k].takeOutbox()) {
          for (size_t o = 0; o < seat.size(); ++o) {
            if (o != k)
              seat[o].receive(people[k], b);
          }
          more = true;
        }
    }
  }
  Match& mover() { return seat.at(seat[0].turn().seats.at(0)); }
};

TEST(Carrier, AMatchWhoseTurnHasHadTheMostStepsEndsThere) {
  // A game that never ends by its own rules ends at limit::kTurnSteps steps of the turn, the start included, scored as
  // an ending (pp-specs PL017, amended 2026-12-24).
  Seats t(2);
  while (!t.seat[0].outcome()) {
    ASSERT_TRUE(t.mover().play(Bytes{1})) << "at " << t.seat[0].length();
    t.deliver();
  }
  for (const Match& m : t.seat) {
    EXPECT_EQ(m.length(), limit::kTurnSteps);
    EXPECT_EQ(countOf(m), limit::kTurnSteps - 1);
    EXPECT_EQ(m.outcome(), (Outcome{Outcome::Kind::Ended, {}}));
  }
  for (Match& m : t.seat)
    EXPECT_FALSE(m.play(Bytes{1})) << "nothing after the end";
  // A move another device makes past the longest match is refused by the format.
  Move late;
  late.match = t.seat[0].id();
  late.index = limit::kMatchIndices;
  late.seat = 0;
  late.action = Action::Play;
  late.payload = Bytes{1};
  EXPECT_EQ(t.seat[1].receive(t.people[0], *encode(late)), Receipt::Refused);
}

TEST(Carrier, AMoveThatEndsTheMatchHasAnIndexHoweverTheSeatsSpendTheirsOutsideTheTurn) {
  // Eight seats, the most. Before every step of the turn, a seat offers a draw while it may, and every other seat but
  // one accepts it, which does not complete it: the most a match can be made to take outside the turn.
  Seats t(limit::kMaxPlayers);
  const size_t n = t.seat.size();
  std::vector<size_t> offers(n, 0);
  while (t.seat[0].length() + 1 < limit::kMatchIndices && countOf(t.seat[0]) + 2 < limit::kTurnSteps) {
    for (size_t k = 0; k < n; ++k) {
      if (!t.seat[k].offerDraw())
        continue;
      ++offers[k];
      t.deliver();
      for (size_t o = 0; o < n; ++o) {
        if (o != k && o != (k + 1) % n) {
          ASSERT_TRUE(t.seat[o].acceptDraw());
        }
      }
      t.deliver();
      ASSERT_FALSE(t.seat[0].outcome());
      break;
    }
    ASSERT_TRUE(t.mover().play(Bytes{1}));
    t.deliver();
  }
  for (size_t k = 0; k < n; ++k) {
    EXPECT_EQ(offers[k], limit::kAsidePerSeat / (n - 1)) << "seat " << k;
    EXPECT_FALSE(t.seat[k].offerDraw()) << "seat " << k << " has spent its indices outside the turn";
  }
  // One step of the turn is left; every seat can still give up, and the giving up has an index.
  EXPECT_EQ(countOf(t.seat[0]) + 2, limit::kTurnSteps);
  EXPECT_LT(t.seat[0].length(), limit::kMatchIndices);
  const Seat quitter = 3;
  ASSERT_TRUE(t.seat[quitter].giveUp());
  t.deliver();
  for (const Match& m : t.seat)
    EXPECT_EQ(m.outcome(), (Outcome{Outcome::Kind::GaveUp, {quitter}}));
}

TEST(Carrier, AMatchHasAtMostEightSeats) {
  // The count that leaves a move that ends a match an index rests on the format's limit on the players' list.
  static_assert(limit::kTurnSteps + limit::kMaxPlayers * (limit::kAsidePerSeat + 1) == limit::kMatchIndices);
  std::vector<PlayerId> people;
  for (size_t k = 0; k <= limit::kMaxPlayers; ++k)
    people.push_back(PlayerId{"seat-" + std::to_string(k)});
  testing::Counting random{1};
  EXPECT_FALSE(
      Match::invite(std::make_shared<CountOnAndOn>(), people, people[0], {}, testing::seedOf(people[0]), random));
  Invitation nine;
  nine.game = "count-on-and-on";
  nine.rules = 1;
  nine.players = people;
  EXPECT_FALSE(encode(nine)) << "nor are its bytes made";
}

TEST(Carrier, AnOfferAndItsAcceptancesAreCountedAgainstTheSeatThatOffers) {
  // Three seats: an offer takes 2 of the offering seat's 16 indices outside the turn, one for each acceptance it can draw
  // that does not complete it, so accepting never runs out.
  Seats t(3);
  for (size_t round = 0; round < limit::kAsidePerSeat / 2; ++round) {
    ASSERT_TRUE(t.seat[0].offerDraw()) << "round " << round;
    t.deliver();
    ASSERT_TRUE(t.seat[1].acceptDraw());
    t.deliver();
    ASSERT_TRUE(t.mover().play(Bytes{1}));
    t.deliver();
  }
  EXPECT_FALSE(t.seat[0].offerDraw());
  ASSERT_TRUE(t.seat[2].offerDraw()) << "one seat's offers do not spend another's";
  t.deliver();
  ASSERT_TRUE(t.seat[0].acceptDraw());
  t.deliver();
  ASSERT_TRUE(t.seat[1].acceptDraw());
  t.deliver();
  for (const Match& m : t.seat)
    EXPECT_EQ(m.outcome(), (Outcome{Outcome::Kind::Drawn, {}}));
}

TEST(Carrier, TwoDevicesOfOnePersonOfferingApartMakeOneOffer) {
  // The same offer at the same place is the same record, so it is counted once (pp-specs PL017, amended 2026-12-24).
  auto t = testing::aStartedMatch(std::make_shared<CountOnAndOn>());
  Match& alice = testing::matchOf(t, 0);
  auto opened = Match::open(t.invitation, kAlice, t.rules, kAlice, testing::seedOf(kAlice));
  ASSERT_TRUE(opened);
  Match other = std::move(*opened);
  for (const auto& [from, bytes] : t.sent) {
    if (!std::holds_alternative<Invitation>(*decode(bytes)))
      other.receive(from, bytes);
  }
  ASSERT_TRUE(alice.offerDraw());
  ASSERT_TRUE(other.offerDraw());
  EXPECT_EQ(alice.takeOutbox(), other.takeOutbox());
}

TEST(Carrier, FourInARowEndsBeforeTheLongestMatch) {
  static_assert(FourInARow::kColumns * FourInARow::kRows + 1 < limit::kTurnSteps);
}

} // namespace
} // namespace pp::play
