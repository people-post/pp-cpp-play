// A match on several devices (docs/KIT.md): every device that holds the same records settles on the same log, in
// whatever order they came; what does not fit is refused; two moves at one index are settled without anyone
// choosing; giving up and draws; devices that compute differently are out of step.
//
// The game is a small one for these tests: the players take turns adding 1, 2 or 3 to a total; whoever reaches 10
// wins.

#include "play/Match.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <memory>
#include <random>

namespace pp::play {
namespace {

class CountToTen : public Rules {
public:
  explicit CountToTen(uint8_t step = 1) : step_(step) {}
  std::string_view game() const override { return "count-to-ten"; }
  uint32_t version() const override { return 1; }
  size_t maxStateBytes() const override { return 4; }
  // state: total, next seat, players, winner + 1 (0: none yet)
  Roe<Bytes> start(size_t players, std::span<const uint8_t> options, const Digest& chance) const override {
    if (!options.empty())
      return Error("no options");
    return Bytes{0, static_cast<uint8_t>(chance[0] % players), static_cast<uint8_t>(players), 0};
  }
  Turn turn(std::span<const uint8_t> s) const override {
    if (s[3] != 0)
      return {};
    return Turn{TurnKind::Open, {s[1]}};
  }
  Roe<Bytes> play(std::span<const uint8_t> s, Seat seat, std::span<const uint8_t> move) const override {
    if (s[3] != 0 || seat != s[1] || move.size() != 1 || move[0] < 1 || move[0] > 3)
      return Error("not allowed");
    Bytes next(s.begin(), s.end());
    // step_ is 1 in the real game; a device built with another computes differently (out of step).
    next[0] = static_cast<uint8_t>(next[0] + move[0] * step_);
    next[1] = static_cast<uint8_t>((seat + 1) % s[2]);
    if (next[0] >= 10)
      next[3] = static_cast<uint8_t>(seat + 1);
    return next;
  }
  std::optional<Outcome> outcome(std::span<const uint8_t> s) const override {
    if (s[3] == 0)
      return std::nullopt;
    return Outcome{Outcome::Kind::Won, {static_cast<Seat>(s[3] - 1)}};
  }

private:
  uint8_t step_;
};

class Counting : public RandomSource {
public:
  explicit Counting(uint8_t first) : next_(first) {}
  void fill(std::span<uint8_t> out) override {
    for (uint8_t& b : out)
      b = next_++;
  }

private:
  uint8_t next_;
};

const PlayerId kAlice{"alice"}, kBob{"bob"};

// The carrier: every device's outbox goes to every other device, from that device's person. A test may hold records
// back and hand them over in any order.
struct Device {
  PlayerId person;
  std::optional<Match> match;
};

struct Table {
  std::shared_ptr<const Rules> rules = std::make_shared<CountToTen>();
  std::vector<std::unique_ptr<Device>> devices;
  std::vector<std::pair<PlayerId, Bytes>> sent; // every record sent, with its sender, in order
  Bytes invitation;

  Device& add(const PlayerId& person, std::shared_ptr<const Rules> r = nullptr) {
    devices.push_back(std::make_unique<Device>(Device{person, std::nullopt}));
    Device& d = *devices.back();
    if (!invitation.empty()) {
      auto m = Match::open(invitation, kAlice, r ? r : rules, person);
      EXPECT_TRUE(m) << m.error().message;
      d.match.emplace(std::move(*m));
    }
    return d;
  }
  // Takes every device's outbox and delivers it to every other device; until nothing more is sent.
  void deliver() {
    for (bool more = true; more;) {
      more = false;
      for (auto& d : devices) {
        for (Bytes& b : d->match->takeOutbox()) {
          sent.emplace_back(d->person, b);
          if (invitation.empty()) {
            invitation = b;
            continue;
          }
          for (auto& other : devices) {
            if (other.get() != d.get() && other->match)
              other->match->receive(d->person, b);
          }
          more = true;
        }
      }
    }
  }
};

// Alice invites Bob; Bob accepts; Alice starts. Who starts comes from their secrets.
Table aStartedMatch() {
  Table t;
  Counting random{1};
  auto alice = std::make_unique<Device>(Device{kAlice, std::nullopt});
  auto m = Match::invite(t.rules, {kAlice, kBob}, kAlice, {}, random);
  EXPECT_TRUE(m);
  alice->match.emplace(std::move(*m));
  t.devices.push_back(std::move(alice));
  t.invitation = t.devices[0]->match->takeOutbox().front();
  t.sent.emplace_back(kAlice, t.invitation);
  t.add(kBob);
  Counting bobRandom{100};
  EXPECT_TRUE(t.devices[1]->match->accept(bobRandom));
  t.deliver();
  return t;
}

Match& matchOf(Table& t, size_t i) {
  return *t.devices[i]->match;
}

// Plays the whole match: whoever's turn it is adds 1, until the end.
void playOut(Table& t) {
  for (int i = 0; i < 20 && !matchOf(t, 0).outcome(); ++i) {
    const Seat next = matchOf(t, 0).turn().seats.at(0);
    for (auto& d : t.devices) {
      if (d->match->self() == next) {
        const uint8_t one = 1;
        ASSERT_TRUE(d->match->play(std::span(&one, 1)));
        break;
      }
    }
    t.deliver();
  }
}

TEST(Match, FromTheInvitationToTheEnd) {
  Table t = aStartedMatch();
  ASSERT_TRUE(matchOf(t, 0).started());
  ASSERT_TRUE(matchOf(t, 1).started());
  EXPECT_EQ(matchOf(t, 0).state(), matchOf(t, 1).state());
  playOut(t);
  ASSERT_TRUE(matchOf(t, 0).outcome());
  EXPECT_EQ(matchOf(t, 0).outcome(), matchOf(t, 1).outcome());
  EXPECT_EQ(matchOf(t, 0).length(), 11u); // the start and ten moves of one
  EXPECT_EQ(matchOf(t, 0).state(), matchOf(t, 1).state());
}

TEST(Match, ANewDeviceRebuildsTheMatchFromTheRecordsInAnyOrderAndRepeated) {
  Table t = aStartedMatch();
  playOut(t);
  const auto records = t.sent;
  for (unsigned seed = 1; seed <= 5; ++seed) {
    auto shuffled = records;
    std::mt19937 rng(seed);
    std::shuffle(shuffled.begin() + 1, shuffled.end(), rng);             // the invitation first: it opens the match
    shuffled.insert(shuffled.end(), records.begin() + 1, records.end()); // and everything again
    auto m = Match::open(records.front().second, kAlice, t.rules, kBob);
    ASSERT_TRUE(m);
    for (const auto& [from, bytes] : shuffled)
      m->receive(from, bytes);
    EXPECT_EQ(m->length(), matchOf(t, 0).length()) << "seed " << seed;
    EXPECT_EQ(m->state(), matchOf(t, 0).state());
    EXPECT_EQ(m->outcome(), matchOf(t, 0).outcome());
  }
}

TEST(Match, AMoveThatFollowsOneNotYetReceivedIsHeldUntilItComes) {
  Table t = aStartedMatch();
  playOut(t);
  auto m = Match::open(t.sent.front().second, kAlice, t.rules, kBob);
  ASSERT_TRUE(m);
  // Everything but the start (index 0, the fourth record: invitation, acceptance, start…).
  std::vector<std::pair<PlayerId, Bytes>> rest(t.sent.begin() + 1, t.sent.end());
  const auto start = std::find_if(rest.begin(), rest.end(), [&](const auto& r) {
    const auto rec = decode(r.second);
    return std::holds_alternative<Move>(*rec) && std::get<Move>(*rec).index == 0;
  });
  const auto startRecord = *start;
  rest.erase(start);
  for (const auto& [from, bytes] : rest) {
    const Receipt r = m->receive(from, bytes);
    if (std::holds_alternative<Move>(*decode(bytes))) {
      EXPECT_EQ(r, Receipt::Held);
    }
  }
  EXPECT_FALSE(m->started());
  EXPECT_EQ(m->receive(startRecord.first, startRecord.second), Receipt::Taken);
  EXPECT_EQ(m->length(), matchOf(t, 0).length());
}

TEST(Match, AMoveFromSomeoneButItsSeatsPersonIsRefused) {
  Table t = aStartedMatch();
  const Seat next = matchOf(t, 0).turn().seats.at(0);
  Match& mover = matchOf(t, next == matchOf(t, 0).self() ? 0 : 1);
  Match& other = &mover == &matchOf(t, 0) ? matchOf(t, 1) : matchOf(t, 0);
  const uint8_t two = 2;
  ASSERT_TRUE(mover.play(std::span(&two, 1)));
  const Bytes move = mover.takeOutbox().front();
  const PlayerId wrong = mover.self() == 0 ? kBob : kAlice; // the other person forwards it as their own
  EXPECT_EQ(other.receive(wrong, move), Receipt::Refused);
  EXPECT_EQ(other.receive(mover.self() == 0 ? kAlice : kBob, move), Receipt::Taken);
}

TEST(Match, OnlyTheAcceptanceTheStartNamesCounts) {
  Table t = aStartedMatch();
  // Bob accepts again after seeing Alice's secret in the start: refused.
  Counting other{200};
  Acceptance again;
  again.match = matchOf(t, 0).id();
  again.seat = 1;
  other.fill(again.secret);
  EXPECT_EQ(matchOf(t, 0).receive(kBob, *encode(again)), Receipt::Refused);
}

// Bob's two devices play different moves at one index; `bobs` hands back both moves' bytes, lower hash first.
struct TwoMoves {
  Table t;
  Bytes lower, higher;
  uint8_t total = 0; // before them
};
TwoMoves bobMovesTwice() {
  TwoMoves r{aStartedMatch()};
  Table& t = r.t;
  Device& bob2 = t.add(kBob);
  for (const auto& [from, bytes] : t.sent) {
    if (!std::holds_alternative<Invitation>(*decode(bytes)))
      bob2.match->receive(from, bytes);
  }
  if (matchOf(t, 0).turn().seats.at(0) == 0) { // Alice moves first, so that it is Bob's turn
    const uint8_t one = 1;
    EXPECT_TRUE(matchOf(t, 0).play(std::span(&one, 1)));
    t.deliver();
  }
  EXPECT_EQ(matchOf(t, 0).turn().seats.at(0), 1);
  r.total = matchOf(t, 0).state()[0];
  const uint8_t two = 2, three = 3;
  EXPECT_TRUE(matchOf(t, 1).play(std::span(&two, 1)));
  EXPECT_TRUE(bob2.match->play(std::span(&three, 1)));
  Bytes a = matchOf(t, 1).takeOutbox().front(), b = bob2.match->takeOutbox().front();
  if (moveHashOf(b) < moveHashOf(a))
    std::swap(a, b);
  r.lower = a;
  r.higher = b;
  return r;
}

uint8_t addedBy(const Bytes& move) {
  return std::get<Move>(*decode(move)).payload.at(0);
}

TEST(Match, OfTwoMovesAtOneIndexWithNothingBuiltOnThemTheLowerHashStands) {
  TwoMoves r = bobMovesTwice();
  Match& alice = matchOf(r.t, 0);
  alice.receive(kBob, r.higher);
  alice.receive(kBob, r.lower);
  EXPECT_EQ(alice.state()[0], r.total + addedBy(r.lower));
  // In the other order, the same.
  auto again = Match::open(r.t.sent.front().second, kAlice, r.t.rules, kAlice);
  ASSERT_TRUE(again);
  for (const auto& [from, bytes] : r.t.sent)
    again->receive(from, bytes);
  again->receive(kBob, r.lower);
  again->receive(kBob, r.higher);
  EXPECT_EQ(again->state(), alice.state());
}

TEST(Match, OfTwoMovesAtOneIndexTheOneAnotherPlayerBuiltOnStands) {
  TwoMoves r = bobMovesTwice();
  Match& alice = matchOf(r.t, 0);
  // Alice has seen only the higher one, and plays on it.
  alice.receive(kBob, r.higher);
  const uint8_t one = 1;
  ASSERT_TRUE(alice.play(std::span(&one, 1)));
  const Bytes answer = alice.takeOutbox().front();
  // The lower one arrives later: it cannot push aside the move Alice answered.
  alice.receive(kBob, r.lower);
  EXPECT_EQ(alice.state()[0], r.total + addedBy(r.higher) + 1);
  // Every other device that holds all three settles the same, whatever it saw first.
  for (size_t i = 1; i < r.t.devices.size(); ++i) {
    Match& m = matchOf(r.t, i);
    m.receive(kBob, r.lower);
    m.receive(kBob, r.higher);
    m.receive(kAlice, answer);
    EXPECT_EQ(m.state(), alice.state()) << "device " << i;
    EXPECT_EQ(m.length(), alice.length());
  }
}

TEST(Match, AMoveThatLostItsIndexIsMadeAgainOnlyIfItStillFits) {
  // Bob's device whose move lost does not play it again at the next index: it is Alice's turn there.
  TwoMoves r = bobMovesTwice();
  r.t.deliver();
  for (auto& d : r.t.devices) {
    d->match->receive(kBob, r.lower);
    d->match->receive(kBob, r.higher);
  }
  r.t.deliver();
  for (auto& d : r.t.devices) {
    EXPECT_EQ(d->match->state()[0], r.total + addedBy(r.lower));
    EXPECT_EQ(d->match->turn().seats, std::vector<Seat>{0}) << "Bob moved once";
  }
}

TEST(Match, GivingUpTakesAnyIndexWhoeverIsToMove) {
  Table t = aStartedMatch();
  const Seat waiting = matchOf(t, 0).turn().seats.at(0) == 0 ? 1 : 0;
  Match& quitter = matchOf(t, waiting == matchOf(t, 0).self() ? 0 : 1);
  ASSERT_TRUE(quitter.giveUp());
  t.deliver();
  for (size_t i = 0; i < 2; ++i) {
    ASSERT_TRUE(matchOf(t, i).outcome());
    EXPECT_EQ(*matchOf(t, i).outcome(), (Outcome{Outcome::Kind::GaveUp, {waiting}}));
  }
  const uint8_t one = 1;
  EXPECT_FALSE(matchOf(t, 0).play(std::span(&one, 1))) << "nothing after the end";
}

TEST(Match, ADrawStandsUntilPlayingOnAndEndsTheMatchOnceAccepted) {
  Table t = aStartedMatch();
  ASSERT_TRUE(matchOf(t, 0).offerDraw());
  t.deliver();
  EXPECT_EQ(matchOf(t, 1).drawOffer(), Seat{0});
  EXPECT_FALSE(matchOf(t, 0).acceptDraw()) << "not one's own offer";
  // Playing on declines it.
  const Seat next = matchOf(t, 0).turn().seats.at(0);
  const uint8_t one = 1;
  ASSERT_TRUE(matchOf(t, next == 0 ? 0 : 1).play(std::span(&one, 1)));
  t.deliver();
  EXPECT_FALSE(matchOf(t, 1).drawOffer());
  ASSERT_TRUE(matchOf(t, 1).offerDraw());
  t.deliver();
  ASSERT_TRUE(matchOf(t, 0).acceptDraw());
  t.deliver();
  for (size_t i = 0; i < 2; ++i)
    EXPECT_EQ(*matchOf(t, i).outcome(), (Outcome{Outcome::Kind::Drawn, {}}));
}

TEST(Match, DevicesThatComputeDifferentlyAreOutOfStep) {
  Table t = aStartedMatch();
  // A third device of Bob's whose rules compute differently (a fault, not a cheat): it stops at the first move.
  Device& odd = t.add(kBob, std::make_shared<CountToTen>(2));
  for (const auto& [from, bytes] : t.sent) {
    if (!std::holds_alternative<Invitation>(*decode(bytes)))
      odd.match->receive(from, bytes);
  }
  const Seat next = matchOf(t, 0).turn().seats.at(0);
  const uint8_t one = 1;
  ASSERT_TRUE(matchOf(t, next == 0 ? 0 : 1).play(std::span(&one, 1)));
  t.deliver();
  const Seat after = matchOf(t, 0).turn().seats.at(0);
  ASSERT_TRUE(matchOf(t, after == 0 ? 0 : 1).play(std::span(&one, 1)));
  t.deliver();
  EXPECT_TRUE(odd.match->outOfStep());
  EXPECT_LT(odd.match->length(), matchOf(t, 0).length());
  EXPECT_FALSE(matchOf(t, 0).outOfStep());
}

} // namespace
} // namespace pp::play
