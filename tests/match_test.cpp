// A match on several devices (docs/KIT.md): every device that holds the same records settles on the same log, in
// whatever order they came; what does not fit is refused; two moves at one index are settled without anyone
// choosing; giving up and draws; devices that compute differently are out of step.
//
// The game is a small one for these tests: the players take turns adding 1, 2 or 3 to a total; whoever reaches 10
// wins.

#include "play/Match.h"
#include "play/games/FourInARow.h"
#include "games.h"
#include "probe.h"
#include "table.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <memory>
#include <random>

namespace pp::play {
namespace {

using testing::Counting;
using testing::Device;
using testing::kAlice;
using testing::kBob;
using testing::matchOf;
using testing::Table;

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

// The table (tests/table.h) with this file's game.
Table aStartedMatch() {
  return testing::aStartedMatch(std::make_shared<CountToTen>());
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
    auto m = Match::open(records.front().second, kAlice, t.rules, kBob, testing::seedOf(kBob));
    ASSERT_TRUE(m);
    for (size_t k = 0; k < shuffled.size(); ++k) {
      m->receive(shuffled[k].first, shuffled[k].second);
      // What it settled from the index each record changed is what settling from index 0 gives.
      if (k % 3 == 0) {
        EXPECT_TRUE(MatchProbe::settlesAsFromZero(*m)) << "seed " << seed << ", record " << k;
      }
    }
    EXPECT_EQ(m->length(), matchOf(t, 0).length()) << "seed " << seed;
    EXPECT_EQ(m->state(), matchOf(t, 0).state());
    EXPECT_EQ(m->outcome(), matchOf(t, 0).outcome());
  }
}

TEST(Match, AMoveThatFollowsOneNotYetReceivedIsHeldUntilItComes) {
  Table t = aStartedMatch();
  playOut(t);
  auto m = Match::open(t.sent.front().second, kAlice, t.rules, kBob, testing::seedOf(kBob));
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
  // Bob accepts again after seeing Alice's secret in the start: held like any record (pp-specs PL018), and nothing
  // changes, since the start names the first.
  Counting other{200};
  Acceptance again;
  again.match = matchOf(t, 0).id();
  again.seat = 1;
  other.fill(again.secret);
  const Bytes later = *encode(again);
  Match& alice = matchOf(t, 0);
  const auto length = alice.length();
  const Bytes state = alice.state();
  EXPECT_EQ(alice.receive(kBob, later), Receipt::Taken);
  EXPECT_EQ(alice.receive(kBob, later), Receipt::Duplicate);
  EXPECT_EQ(alice.length(), length);
  EXPECT_EQ(alice.state(), state);
  EXPECT_TRUE(MatchProbe::settlesAsFromZero(alice));
}

TEST(Match, DevicesHoldTheSameAcceptancesWhenTheyCameAndSettleTheSameOnTwoStarts) {
  // A second start naming another acceptance of Bob's: a device that had that acceptance before the first start and
  // one that had it after hold the same, and settle the same, in every order.
  Table t = aStartedMatch();
  Counting other{200};
  Acceptance again;
  again.match = matchOf(t, 0).id();
  again.seat = 1;
  other.fill(again.secret);
  const Bytes later = *encode(again);
  auto inviter = Match::open(t.invitation, kAlice, t.rules, kAlice, testing::seedOf(kAlice));
  ASSERT_TRUE(inviter);
  ASSERT_EQ(inviter->receive(kBob, later), Receipt::Taken);
  const auto made = inviter->takeOutbox();
  ASSERT_FALSE(made.empty()) << "the inviter's device starts on the acceptance it holds";
  std::vector<std::pair<PlayerId, Bytes>> records;
  for (const auto& [from, bytes] : t.sent)
    if (!std::holds_alternative<Invitation>(*decode(bytes)))
      records.emplace_back(from, bytes);
  records.emplace_back(kBob, later);
  records.emplace_back(kAlice, made.front());
  std::sort(records.begin(), records.end());
  std::optional<MoveHash> first;
  size_t orders = 0;
  do {
    auto m = Match::open(t.invitation, kAlice, t.rules, kBob, testing::seedOf(kBob));
    ASSERT_TRUE(m);
    for (const auto& [from, bytes] : records)
      EXPECT_NE(m->receive(from, bytes), Receipt::Refused) << "order " << orders;
    ASSERT_GE(m->length(), 1u);
    if (!first)
      first = MatchProbe::logAt(*m, 0);
    EXPECT_EQ(MatchProbe::logAt(*m, 0), *first) << "order " << orders;
    EXPECT_TRUE(MatchProbe::settlesAsFromZero(*m));
    ++orders;
  } while (std::next_permutation(records.begin(), records.end()));
  EXPECT_GE(orders, 6u);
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
  auto again = Match::open(r.t.sent.front().second, kAlice, r.t.rules, kAlice, testing::seedOf(kAlice));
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

// What a match holds off its log is bounded (docs/FORMAT.md § Limits).

// A device of `person`, opened afresh and given every record sent so far.
Match aDeviceOf(const Table& t, const PlayerId& person) {
  auto m = Match::open(t.invitation, kAlice, t.rules, person, testing::seedOf(person));
  EXPECT_TRUE(m);
  for (const auto& [from, bytes] : t.sent)
    m->receive(from, bytes);
  return std::move(*m);
}

TEST(Match, EveryMoveOfASeatAtOneIndexIsHeld) {
  // The mover's person on seven devices, each playing another column at the same index: a device holds every one
  // (pp-specs PL018), and one stands.
  Table t = testing::aStartedMatch(std::make_shared<games::FourInARow>());
  const Seat seat = matchOf(t, 0).turn().seats.at(0);
  const PlayerId person = matchOf(t, 0).invitation().players[seat];
  Match& other = matchOf(t, seat == matchOf(t, 0).self() ? 1 : 0);
  std::vector<Bytes> moves;
  for (uint8_t column = 0; column < 7; ++column) {
    Match device = aDeviceOf(t, person);
    ASSERT_TRUE(device.play(std::span(&column, 1)));
    moves.push_back(device.takeOutbox().back());
  }
  for (size_t i = 0; i < moves.size(); ++i)
    EXPECT_NE(other.receive(person, moves[i]), Receipt::Refused) << "move " << i;
  EXPECT_EQ(other.receive(person, moves.front()), Receipt::Duplicate);
  EXPECT_EQ(other.length(), matchOf(t, seat == matchOf(t, 0).self() ? 0 : 1).length() + 1);
}

// The plays the mover's person could make at the next index, from devices of theirs, highest hash last.
std::vector<std::pair<MoveHash, Bytes>> playsOf(const Table& t, const PlayerId& person) {
  std::vector<std::pair<MoveHash, Bytes>> plays;
  for (uint8_t column = 0; column < 7; ++column) {
    Match device = aDeviceOf(t, person);
    EXPECT_TRUE(device.play(std::span(&column, 1)));
    Bytes b = device.takeOutbox().back();
    plays.emplace_back(moveHashOf(b), std::move(b));
  }
  std::sort(plays.begin(), plays.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
  return plays;
}

TEST(Match, MoreMovesAtAnIndexDoNotPushOutAMoveTheOtherSeatBuiltOn) {
  // A seat plays, the other seat builds on it, and the seat then makes four more moves at that index, each with a
  // lower hash. The move built on stays: nothing held is pushed out (pp-specs PL018), and the branch both seats played
  // on outweighs any move of one (PL011).
  Table t = testing::aStartedMatch(std::make_shared<games::FourInARow>());
  const Seat seat = matchOf(t, 0).turn().seats.at(0);
  const size_t moverAt = seat == matchOf(t, 0).self() ? 0 : 1;
  const PlayerId person = matchOf(t, moverAt).invitation().players[seat];
  Match& other = matchOf(t, 1 - moverAt);
  const auto plays = playsOf(t, person);
  const auto& played = plays.back();
  const uint64_t k = other.length();
  ASSERT_NE(other.receive(person, played.second), Receipt::Refused);
  const uint8_t three = 3;
  ASSERT_TRUE(other.play(std::span(&three, 1)));
  ASSERT_EQ(other.length(), k + 2);
  for (size_t i = 0; i < 4; ++i)
    (void)other.receive(person, plays[i].second);
  EXPECT_EQ(MatchProbe::logAt(other, k), played.first);
  EXPECT_EQ(other.length(), k + 2) << "the other seat's move stands";
}

TEST(Match, DevicesGivenTheSameMovesInAnyOrderSettleTheSame) {
  // Seven moves of one seat at one index, and an answer of the other person's to the highest hash. A device that had
  // that move first and one that had the other six first hold the same and settle the same, on the answered move
  // (pp-specs PL018).
  Table t = testing::aStartedMatch(std::make_shared<games::FourInARow>());
  const Seat seat = matchOf(t, 0).turn().seats.at(0);
  const PlayerId person = matchOf(t, 0).invitation().players[seat];
  const PlayerId otherPerson = person == kAlice ? kBob : kAlice;
  const auto plays = playsOf(t, person);
  const auto& played = plays.back();
  Match first = aDeviceOf(t, otherPerson);
  ASSERT_NE(first.receive(person, played.second), Receipt::Refused);
  const uint64_t k = first.length() - 1;
  const uint8_t three = 3;
  ASSERT_TRUE(first.play(std::span(&three, 1)));
  const Bytes answer = first.takeOutbox().back();
  Match late = aDeviceOf(t, otherPerson);
  for (size_t i = 0; i + 1 < plays.size(); ++i)
    ASSERT_NE(late.receive(person, plays[i].second), Receipt::Refused);
  EXPECT_EQ(late.receive(person, played.second), Receipt::Kept);
  EXPECT_EQ(late.receive(otherPerson, answer), Receipt::Taken);
  for (size_t i = 0; i + 1 < plays.size(); ++i)
    (void)first.receive(person, plays[i].second);
  for (const Match* m : {&first, &late}) {
    EXPECT_EQ(MatchProbe::logAt(*m, k), played.first);
    EXPECT_EQ(m->length(), k + 2);
  }
}

TEST(Match, AMovePastTheLongestMatchOrFromSomeoneNotPlayingIsRefused) {
  // A move is held whatever its index past the log (pp-specs PL018), up to the last index a match has (PL017).
  Table t = aStartedMatch();
  Match& alice = matchOf(t, 0);
  Move far;
  far.match = alice.id();
  far.seat = 1;
  far.action = Action::GiveUp;
  for (const uint64_t index :
       {uint64_t{alice.length() + 64}, uint64_t{alice.length() + 65}, limit::kMatchIndices - 1}) {
    far.index = index;
    EXPECT_EQ(alice.receive(kBob, *encode(far)), Receipt::Held) << index;
  }
  far.index = limit::kMatchIndices;
  EXPECT_EQ(alice.receive(kBob, *encode(far)), Receipt::Refused);
  // Someone who is not playing (watching the conversation the match is carried in) is refused at any index.
  far.index = alice.length() + 1;
  EXPECT_EQ(alice.receive(PlayerId{"carol"}, *encode(far)), Receipt::Refused);
}

TEST(Match, APersonsRecordsAreHeldUpToTheCarriersBound) {
  // At most limit::kPerPerson records of one person in one match, of every kind (pp-specs PL017 C7, PL018): past it a
  // device refuses the rest, as a carrier that keeps C7 never gives them. Bob has his acceptance held already.
  Table t = aStartedMatch();
  Match& alice = matchOf(t, 0);
  Move m;
  m.match = alice.id();
  m.seat = 1;
  m.action = Action::GiveUp;
  m.index = alice.length() + 1;
  std::vector<Bytes> sent;
  for (size_t i = 1; i < limit::kPerPerson; ++i) {
    m.state.bytes[0] = static_cast<uint8_t>(i);
    m.state.bytes[1] = static_cast<uint8_t>(i >> 8);
    sent.push_back(*encode(m));
    ASSERT_EQ(alice.receive(kBob, sent.back()), Receipt::Held) << i;
  }
  m.state.bytes[2] = 1;
  EXPECT_EQ(alice.receive(kBob, *encode(m)), Receipt::Refused) << "past the bound";
  EXPECT_EQ(alice.receive(kBob, sent.front()), Receipt::Duplicate) << "one held already";
}

TEST(Match, EveryAcceptanceOfASeatIsHeld) {
  auto rules = std::make_shared<CountToTen>();
  Counting random{1};
  auto alice = Match::invite(rules, {kAlice, kBob}, kAlice, {}, testing::seedOf(kAlice), random);
  ASSERT_TRUE(alice);
  const Bytes invitation = alice->takeOutbox().front();
  // One of Bob's devices holds the acceptances of his others: it never starts the match, so all are held (pp-specs
  // PL018). A person's devices make one acceptance; these differ, as if each had another seed.
  auto holder = Match::open(invitation, kAlice, rules, kBob, testing::seedOf(kBob));
  ASSERT_TRUE(holder);
  for (size_t i = 0; i < 6; ++i) {
    auto device = Match::open(invitation, kAlice, rules, kBob, testing::seedOf(kBob, static_cast<uint8_t>(10 + i)));
    ASSERT_TRUE(device->accept());
    EXPECT_EQ(holder->receive(kBob, device->takeOutbox().front()), Receipt::Taken) << "acceptance " << i;
  }
}

TEST(Match, AnAcceptanceCountsInItsPersonsRecords) {
  // Acceptances are held like any record of their person, inside the person's 4096 (pp-specs PL018, PL019): with
  // Bob at his bound, a further acceptance of his is refused like a further move.
  Table t = aStartedMatch();
  Match& alice = matchOf(t, 0);
  const auto acceptance = [&](uint8_t v) {
    Acceptance a;
    a.match = alice.id();
    a.seat = 1;
    a.secret.fill(v);
    return *encode(a);
  };
  Move ahead;
  ahead.match = alice.id();
  ahead.index = 300;
  ahead.previous.bytes.fill(7);
  ahead.seat = 1;
  ahead.action = Action::Play;
  // Bob's acceptance, his moves far ahead, and one more acceptance make 4096.
  for (size_t i = 0; i + 2 < limit::kPerPerson; ++i) {
    ahead.payload = {static_cast<uint8_t>(i >> 8), static_cast<uint8_t>(i)};
    ASSERT_EQ(alice.receive(kBob, *encode(ahead)), Receipt::Held) << i;
  }
  EXPECT_EQ(alice.receive(kBob, acceptance(1)), Receipt::Taken);
  EXPECT_EQ(alice.receive(kBob, acceptance(2)), Receipt::Refused);
  ahead.payload = {0xff, 0xff};
  EXPECT_EQ(alice.receive(kBob, *encode(ahead)), Receipt::Refused);
  EXPECT_EQ(alice.receive(kBob, acceptance(1)), Receipt::Duplicate) << "one held is still known";
}

TEST(Match, AStartBeforeTheAcceptanceItNamesIsHeld) {
  Table t = aStartedMatch();
  ASSERT_EQ(t.sent.size(), 3u); // the invitation, Bob's acceptance, Alice's start
  ASSERT_EQ(t.sent[1].first, kBob);
  auto m = Match::open(t.invitation, kAlice, t.rules, kBob, testing::seedOf(kBob));
  ASSERT_TRUE(m);
  EXPECT_EQ(m->receive(kAlice, t.sent[2].second), Receipt::Held);
  EXPECT_FALSE(m->started());
  EXPECT_EQ(m->receive(kBob, t.sent[1].second), Receipt::Taken);
  EXPECT_TRUE(m->started());
}

TEST(Match, OptionsTheGameRefusesMakeNoMatch) {
  auto rules = std::make_shared<CountToTen>();
  Counting random{1};
  EXPECT_FALSE(Match::invite(rules, {kAlice, kBob}, kAlice, Bytes{1}, testing::seedOf(kAlice), random));
  // Such an invitation made by hand does not open either.
  Invitation inv;
  inv.game = "count-to-ten";
  inv.rules = 1;
  inv.options = {1};
  inv.players = {kAlice, kBob};
  inv.inviter = 0;
  EXPECT_FALSE(Match::open(*encode(inv), kAlice, rules, kBob, testing::seedOf(kBob)));
}

// Two moves of one seat at one index (pp-specs PL011): the one with the most changes of seat along a branch that starts
// with it stands, so a branch both players played on is not replaced by one late move.

// A device of `person` holding the table's records and then `more`, each from its seat's person, in order.
Match holding(const Table& t, const PlayerId& person, const std::vector<const Bytes*>& more) {
  Match m = aDeviceOf(t, person);
  for (const Bytes* b : more) {
    const Move mv = std::get<Move>(*decode(*b));
    m.receive(m.invitation().players.at(mv.seat), *b);
  }
  return m;
}

Bytes playOne(Match& m) {
  const uint8_t one = 1;
  EXPECT_TRUE(m.play(std::span(&one, 1)));
  return m.takeOutbox().back();
}

TEST(Match, ABranchBothPlayedOnIsNotReplacedByOneLateMove) {
  TwoMoves r = bobMovesTwice();
  const uint64_t before = matchOf(r.t, 0).length();
  // Alice answers the higher of Bob's two moves, and Bob answers her on that branch.
  Match alice = holding(r.t, kAlice, {&r.higher});
  const Bytes answer = playOne(alice);
  Match bob = holding(r.t, kBob, {&r.higher, &answer});
  const Bytes bobsAnswer = playOne(bob);
  // A device of Alice's that was offline builds on the lower one.
  Match offline = holding(r.t, kAlice, {&r.lower});
  const Bytes late = playOne(offline);
  // Whatever order a device gets them in, the branch both played on stands.
  std::vector<const Bytes*> records{&r.higher, &r.lower, &answer, &bobsAnswer, &late};
  std::sort(records.begin(), records.end());
  do {
    Match m = holding(r.t, kAlice, records);
    EXPECT_EQ(m.length(), before + 3);
    EXPECT_EQ(m.state()[0], r.total + addedBy(r.higher) + 2);
    EXPECT_TRUE(MatchProbe::settlesAsFromZero(m));
  } while (std::next_permutation(records.begin(), records.end()));
}

TEST(Match, UntilTheForkingSeatAnswersTheOtherSeatDecidesBetweenItsTwoMoves) {
  // The window pp-specs PL011 states: Alice may pick either of Bob's two moves by building only on it, the higher
  // included; while Bob has not answered, a build on the other makes both weigh the same, and the lower hash stands.
  TwoMoves r = bobMovesTwice();
  Match alice = holding(r.t, kAlice, {&r.higher});
  const Bytes onHigher = playOne(alice);
  Match m = holding(r.t, kAlice, {&r.lower, &r.higher, &onHigher});
  EXPECT_EQ(m.state()[0], r.total + addedBy(r.higher) + 1) << "the higher, built on, stands";
  Match other = holding(r.t, kAlice, {&r.lower});
  const Bytes onLower = playOne(other);
  m.receive(kAlice, onLower);
  EXPECT_EQ(m.state()[0], r.total + addedBy(r.lower) + 1) << "both built on: the lower stands";
  EXPECT_TRUE(MatchProbe::settlesAsFromZero(m));
}

TEST(Match, BarredItSettlesAsADeviceThatNeverHeldTheMoveNotTaken) {
  // Bob made two moves at one index. This device plays on the lower; Alice's other device played on the higher. The two
  // weigh the same and the lower stands, by a move the carrier then never takes (pp-specs PL017 C7): taking it away
  // takes weight from the fork below it, so the device settles again from the start.
  TwoMoves r = bobMovesTwice();
  Match aliceHigh = holding(r.t, kAlice, {&r.higher});
  const Bytes onHigher = playOne(aliceHigh);
  Match m = holding(r.t, kAlice, {&r.lower});
  const uint8_t one = 1;
  ASSERT_TRUE(m.play(std::span(&one, 1))); // stays in its outbox
  m.receive(kBob, r.higher);
  m.receive(kAlice, onHigher);
  EXPECT_EQ(m.state()[0], r.total + addedBy(r.lower) + 1);
  m.bar();
  const Match others = holding(r.t, kAlice, {&r.lower, &r.higher, &onHigher});
  EXPECT_EQ(m.length(), others.length());
  EXPECT_EQ(m.state(), others.state());
  EXPECT_TRUE(MatchProbe::settlesAsFromZero(m));
}

TEST(Match, AMoveOfTheForkingSeatAfterItsOwnIsNoAnswer) {
  // Bob offers a draw after the lower of his two moves: no change of seat, so the higher, which Alice built on, still
  // stands; and Alice building on that offer makes the two branches weigh the same again.
  TwoMoves r = bobMovesTwice();
  Match alice = holding(r.t, kAlice, {&r.higher});
  const Bytes onHigher = playOne(alice);
  Match bob = holding(r.t, kBob, {&r.lower});
  ASSERT_TRUE(bob.offerDraw());
  const Bytes offer = bob.takeOutbox().back();
  Match m = holding(r.t, kAlice, {&r.lower, &r.higher, &onHigher, &offer});
  EXPECT_EQ(m.state()[0], r.total + addedBy(r.higher) + 1);
  EXPECT_FALSE(m.drawOffer());
  Match other = holding(r.t, kAlice, {&r.lower, &offer});
  const Bytes onOffer = playOne(other);
  m.receive(kAlice, onOffer);
  EXPECT_EQ(m.state()[0], r.total + addedBy(r.lower) + 1);
  EXPECT_TRUE(MatchProbe::settlesAsFromZero(m));
}

TEST(Match, WhenTheOtherSeatBuildsOnBothItsTwoMovesAreAForkOfItsOwn) {
  // pp-specs PL011's last case. Bob made two moves at one index; Alice's two devices build one on each: the two weigh
  // the same and the lower stands. Bob answers on the higher's branch, and it stands. Alice's two moves are now her own
  // fork, with the same window one index later the other way round: until she answers on the branch Bob built on,
  // Bob could still tie it by answering the other. Once she has, neither goes back alone.
  TwoMoves r = bobMovesTwice();
  const uint64_t before = matchOf(r.t, 0).length();
  Match aliceHigh = holding(r.t, kAlice, {&r.higher});
  const Bytes onHigher = playOne(aliceHigh);
  Match aliceLow = holding(r.t, kAlice, {&r.lower});
  const Bytes onLower = playOne(aliceLow);
  Match m = holding(r.t, kAlice, {&r.higher, &r.lower, &onHigher, &onLower});
  EXPECT_EQ(m.state()[0], r.total + addedBy(r.lower) + 1) << "both built on: the lower stands";

  Match bob = holding(r.t, kBob, {&r.higher, &onHigher});
  const Bytes bobOnHigher = playOne(bob);
  m.receive(kBob, bobOnHigher);
  EXPECT_EQ(m.length(), before + 3);
  EXPECT_EQ(m.state()[0], r.total + addedBy(r.higher) + 2) << "Bob answered on the higher's branch";

  // While Alice has not answered, Bob's answer on the other branch would tie it again, and the lower would stand.
  Match otherBob = holding(r.t, kBob, {&r.lower, &onLower});
  const Bytes bobOnLower = playOne(otherBob);
  Match open = holding(r.t, kAlice, {&r.higher, &r.lower, &onHigher, &onLower, &bobOnHigher, &bobOnLower});
  EXPECT_EQ(open.state()[0], r.total + addedBy(r.lower) + 2);

  // Alice answers Bob on the higher's branch: the window is closed. Bob's answer on the lower branch, and an offer
  // Alice makes after her own move there, move nothing back.
  Match alice = holding(r.t, kAlice, {&r.higher, &onHigher, &bobOnHigher});
  const Bytes aliceAgain = playOne(alice);
  m.receive(kAlice, aliceAgain);
  ASSERT_EQ(m.length(), before + 4);
  const Bytes state = m.state();
  m.receive(kBob, bobOnLower);
  ASSERT_TRUE(aliceLow.offerDraw());
  const Bytes offerOnLower = aliceLow.takeOutbox().back();
  m.receive(kAlice, offerOnLower);
  EXPECT_EQ(m.length(), before + 4);
  EXPECT_EQ(m.state(), state);
  EXPECT_TRUE(MatchProbe::settlesAsFromZero(m));
  // A device that gets every one of these records, in the reverse order, holds the same.
  Match reversed = holding(
      r.t, kAlice, {&offerOnLower, &aliceAgain, &bobOnLower, &bobOnHigher, &onLower, &onHigher, &r.lower, &r.higher});
  EXPECT_EQ(reversed.length(), m.length());
  EXPECT_EQ(reversed.state(), m.state());
}

// Every seat rolls at once; the value says who wins. state: the number of seats, then 0 or 1 + the winner.
class RollAll final : public Rules {
public:
  std::string_view game() const override { return "roll-all"; }
  uint32_t version() const override { return 1; }
  size_t maxStateBytes() const override { return 2; }
  Roe<Bytes> start(size_t players, std::span<const uint8_t>, const Digest&) const override {
    return Bytes{static_cast<uint8_t>(players), 0};
  }
  Turn turn(std::span<const uint8_t> s) const override {
    if (s[1] != 0)
      return {};
    Turn t{TurnKind::Chance, {}};
    for (Seat k = 0; k < s[0]; ++k)
      t.seats.push_back(k);
    return t;
  }
  Roe<Bytes> play(std::span<const uint8_t>, Seat, std::span<const uint8_t>) const override { return Error("none"); }
  Roe<Bytes> chance(std::span<const uint8_t> s, const Digest& value) const override {
    return Bytes{s[0], static_cast<uint8_t>(1 + value[0] % s[0])};
  }
  std::optional<Outcome> outcome(std::span<const uint8_t> s) const override {
    if (s[1] == 0)
      return std::nullopt;
    return Outcome{Outcome::Kind::Won, {static_cast<Seat>(s[1] - 1)}};
  }
};

TEST(Match, ThreeSeatsCommitAndRevealAtOnceInTwoStepsOfThreeMoves) {
  // pp-specs PL014: seats that move at once make one step, so none of them makes its move again. Three seats commit
  // before any has seen another's, then reveal the same way: six moves after the start, and one outcome everywhere.
  // (Chained one move per index, as before steps, the same round took 24 records.)
  auto rules = std::make_shared<RollAll>();
  const PlayerId carol{"carol"};
  Counting random{1};
  testing::Table t;
  t.rules = rules;
  auto alice = std::make_unique<testing::Device>(testing::Device{kAlice, std::nullopt});
  auto m = Match::invite(rules, {kAlice, kBob, carol}, kAlice, {}, testing::seedOf(kAlice), random);
  ASSERT_TRUE(m) << m.error().message;
  alice->match.emplace(std::move(*m));
  t.devices.push_back(std::move(alice));
  t.invitation = matchOf(t, 0).takeOutbox().front();
  t.sent.emplace_back(kAlice, t.invitation);
  t.add(kBob);
  t.add(carol);
  ASSERT_TRUE(matchOf(t, 1).accept());
  ASSERT_TRUE(matchOf(t, 2).accept());
  t.deliver();
  ASSERT_TRUE(matchOf(t, 0).started());
  const size_t before = t.sent.size();
  for (size_t i = 0; i < 3; ++i)
    ASSERT_TRUE(matchOf(t, i).commit({})) << "seat " << i;
  t.deliver();
  for (size_t i = 0; i < 3; ++i) {
    ASSERT_EQ(matchOf(t, i).due(), Due::Reveal) << "seat " << i;
    ASSERT_TRUE(matchOf(t, i).reveal());
  }
  t.deliver();
  EXPECT_EQ(t.sent.size() - before, 6u);
  ASSERT_TRUE(matchOf(t, 0).outcome());
  for (size_t i = 0; i < 3; ++i) {
    EXPECT_EQ(matchOf(t, i).outcome(), matchOf(t, 0).outcome()) << "seat " << i;
    EXPECT_EQ(matchOf(t, i).length(), 3u) << "the start, the commitments, the reveals";
    EXPECT_TRUE(MatchProbe::settlesAsFromZero(matchOf(t, i)));
  }
}

} // namespace
} // namespace pp::play
