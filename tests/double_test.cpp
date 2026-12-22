// pp-specs PL016 (proposed): two different commitments of one seat for one step of commitments count as that seat's
// give-up at the reveal index, standing as an ending does (void once every seat has moved above the reveal step).
// The cases asked for before it goes to pp-specs.

#include "fork.h"
#include "games.h"
#include "play/Hash.h"
#include "play/Match.h"
#include "play/Record.h"
#include "probe.h"
#include "table.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <memory>
#include <set>
#include <vector>

namespace pp::play {
namespace {

using testing::Counting;
using testing::Fork;
using testing::HighCard;
using testing::kAlice;
using testing::kBob;
using testing::seedOf;

// A second commitment of the same seat, at the same index, after the same step: the record `real` with another
// commitment, as a seat that does not follow the kit makes it.
Bytes forged(const Bytes& real, uint8_t fill) {
  Move m = std::get<Move>(*decode(real));
  m.payload.assign(32, fill);
  return *encode(m);
}

// High card that scores a give-up on the points so far, as Echo scores one as an ending: the seat ahead wins.
class HighCardOnPoints final : public Rules {
public:
  HighCard base;
  std::string_view game() const override { return base.game(); }
  uint32_t version() const override { return base.version(); }
  size_t maxStateBytes() const override { return base.maxStateBytes(); }
  Roe<Bytes> start(size_t n, std::span<const uint8_t> o, const Digest& c) const override { return base.start(n, o, c); }
  Turn turn(std::span<const uint8_t> s) const override { return base.turn(s); }
  Roe<Bytes> play(std::span<const uint8_t> s, Seat seat, std::span<const uint8_t> m) const override {
    return base.play(s, seat, m);
  }
  std::optional<Outcome> outcome(std::span<const uint8_t> s) const override { return base.outcome(s); }
  std::optional<Outcome> gaveUp(std::span<const uint8_t> s, Seat, std::span<const HeldMove> open) const override {
    // The seats whose reveals were handed are named in a draw, so a test sees them.
    if (s[2] == s[3]) {
      Outcome o{Outcome::Kind::Drawn, {}};
      for (const HeldMove& h : open)
        o.seats.push_back(h.seat);
      return o;
    }
    return Outcome{Outcome::Kind::Won, {static_cast<Seat>(s[2] > s[3] ? 0 : 1)}};
  }
};

// Alice commits 2, Bob 3, Bob's device reveals. Returns the index in `sent` of Alice's and Bob's commits.
std::pair<size_t, size_t> commitAndBobReveals(Fork& f) {
  const uint8_t two = 2, three = 3;
  EXPECT_TRUE(f.a1->commit(std::span(&two, 1)));
  const size_t a = f.take(*f.a1, kAlice);
  f.giveOne(*f.b1, a);
  EXPECT_TRUE(f.b1->commit(std::span(&three, 1)));
  const size_t b = f.take(*f.b1, kBob);
  EXPECT_TRUE(f.b1->reveal());
  f.take(*f.b1, kBob);
  return {a, b};
}

TEST(Double, ADoubleAfterTheOthersRevealEndsTheMatchAsTheSeatsGiveUpWhicheverStepIsLower) {
  std::set<bool> orders;
  for (uint8_t v = 1; v <= 16; ++v) {
    Fork f(std::make_shared<HighCard>(), v);
    const auto [a, b] = commitAndBobReveals(f);
    f.sent.emplace_back(kAlice, forged(f.sent[a].second, v));
    const MoveHash bob = moveHashOf(f.sent[b].second);
    orders.insert(stepHashOf(std::vector<MoveHash>{moveHashOf(f.sent.back().second), bob}) <
                  stepHashOf(std::vector<MoveHash>{moveHashOf(f.sent[a].second), bob}));
    for (Match* m : f.all()) {
      f.give(*m, 0);
      EXPECT_EQ(m->outcome(), (Outcome{Outcome::Kind::GaveUp, {0}}));
      EXPECT_EQ(m->length(), 2u) << "the start and the step of commitments";
      EXPECT_EQ(m->due(), Due::Nothing);
      EXPECT_TRUE(MatchProbe::settlesAsFromZero(*m));
    }
  }
  EXPECT_EQ(orders.size(), 2u) << "the second step both lower and higher";
}

TEST(Double, TheOthersRevealsAreHandedWhicheverStepOfCommitmentsTheLogTook) {
  std::set<bool> orders;
  for (uint8_t v = 1; v <= 16; ++v) {
    Fork f(std::make_shared<HighCardOnPoints>(), v);
    const auto [a, b] = commitAndBobReveals(f);
    f.sent.emplace_back(kAlice, forged(f.sent[a].second, v));
    const MoveHash bob = moveHashOf(f.sent[b].second);
    orders.insert(stepHashOf(std::vector<MoveHash>{moveHashOf(f.sent.back().second), bob}) <
                  stepHashOf(std::vector<MoveHash>{moveHashOf(f.sent[a].second), bob}));
    for (Match* m : f.all()) {
      f.give(*m, 0);
      EXPECT_EQ(m->outcome(), (Outcome{Outcome::Kind::Drawn, {1}})) << "Bob's reveal handed, Alice's not";
    }
  }
  EXPECT_EQ(orders.size(), 2u);
}

TEST(Double, ACommitmentWhileTheStepOfCommitmentsIsOpenIsEvidenceAlone) {
  // Alice's double before Bob commits: no complete step holds either, and the match ends before that step.
  Fork f(std::make_shared<HighCardOnPoints>());
  const uint8_t two = 2;
  ASSERT_TRUE(f.a1->commit(std::span(&two, 1)));
  const size_t a = f.take(*f.a1, kAlice);
  f.sent.emplace_back(kAlice, forged(f.sent[a].second, 9));
  for (Match* m : f.all()) {
    f.give(*m, 0);
    EXPECT_EQ(m->outcome(), (Outcome{Outcome::Kind::Drawn, {}}));
    EXPECT_EQ(m->length(), 1u);
  }
}

TEST(Double, DevicesGivenTheDoubleInAnyOrderAgree) {
  Fork f(std::make_shared<HighCard>());
  const auto [a, b] = commitAndBobReveals(f);
  (void)b;
  f.sent.emplace_back(kAlice, forged(f.sent[a].second, 5));
  std::vector<size_t> order;
  for (size_t i = 0; i < f.sent.size(); ++i)
    order.push_back(i);
  // Every order of the round's records (the start's first).
  const auto first = order.begin() + static_cast<std::ptrdiff_t>(a);
  int orders = 0;
  do {
    for (const PlayerId& person : {kAlice, kBob}) {
      Match d = std::move(*Match::open(f.invitation, kAlice, f.rules, person, seedOf(person)));
      for (size_t i : order)
        d.receive(f.sent[i].first, f.sent[i].second);
      f.give(d, 0); // and again, as the carrier gives
      EXPECT_EQ(d.outcome(), (Outcome{Outcome::Kind::GaveUp, {0}}));
      EXPECT_EQ(d.length(), 2u);
    }
    ++orders;
  } while (std::next_permutation(first, order.end()));
  EXPECT_EQ(orders, 24);
}

TEST(Double, ADoubleAfterAnHonestRoundStandsUntilEverySeatPlaysOnAndGetsNoMoreThanGivingUp) {
  // Alice commits 7 and reveals honestly, Bob 3: the round is played (Alice 1, Bob 0). Then she releases a second
  // commitment for that round. Before every seat has moved above the reveals it stands, and gives what giving up at
  // the head would: in a game where giving up loses, a loss; in one that scores it on points, the same points. Once
  // both have committed in the next round it is void.
  for (const bool onPoints : {false, true}) {
    const auto rules =
        onPoints ? std::shared_ptr<const Rules>(std::make_shared<HighCardOnPoints>()) : std::make_shared<HighCard>();
    const uint8_t seven = 7, three = 3;
    for (const int above : {0, 1, 2}) { // seats with a commitment in the next round
      Fork f(rules);
      ASSERT_TRUE(f.a1->commit(std::span(&seven, 1)));
      const size_t a = f.take(*f.a1, kAlice);
      f.giveOne(*f.b1, a);
      ASSERT_TRUE(f.b1->commit(std::span(&three, 1)));
      f.giveOne(*f.a1, f.take(*f.b1, kBob));
      ASSERT_TRUE(f.a1->reveal());
      ASSERT_TRUE(f.b1->reveal());
      f.giveOne(*f.b1, f.take(*f.a1, kAlice));
      f.giveOne(*f.a1, f.take(*f.b1, kBob));
      ASSERT_EQ(f.a1->state(), (Bytes{10, 10, 1, 0}));
      if (above >= 1) {
        ASSERT_TRUE(f.b1->commit(std::span(&three, 1)));
        f.giveOne(*f.a1, f.take(*f.b1, kBob));
      }
      if (above == 2) {
        ASSERT_TRUE(f.a1->commit(std::span(&three, 1)));
        f.take(*f.a1, kAlice);
      }
      // What giving up at the head now gives, on a device of Alice's given everything so far.
      for (Match* m : f.all())
        f.give(*m, 0);
      Match head = std::move(*Match::open(f.invitation, kAlice, f.rules, kAlice, seedOf(kAlice)));
      f.give(head, 0);
      ASSERT_TRUE(head.giveUp());
      const std::optional<Outcome> givingUp = head.outcome();

      f.sent.emplace_back(kAlice, forged(f.sent[a].second, 9));
      for (Match* m : f.all()) {
        f.give(*m, 0);
        if (above == 2) {
          EXPECT_FALSE(m->outcome()) << "every seat played on: void";
        } else {
          EXPECT_EQ(m->outcome(), givingUp) << (onPoints ? "on points" : "giving up loses") << ", above " << above;
          EXPECT_EQ(m->length(), 3u) << "stopped after the reveals";
        }
      }
    }
  }
}

TEST(Double, TwoSeatsDoublingAtOneIndexEndTheMatchNamingTheLowerSeat) {
  Fork f(std::make_shared<HighCard>());
  const auto [a, b] = commitAndBobReveals(f);
  f.sent.emplace_back(kBob, forged(f.sent[b].second, 4));
  f.sent.emplace_back(kAlice, forged(f.sent[a].second, 5));
  for (Match* m : f.all()) {
    f.give(*m, 0);
    EXPECT_EQ(m->outcome(), (Outcome{Outcome::Kind::GaveUp, {0}}));
  }
}

TEST(Double, ACommitmentForASeatGivenByAnotherPersonIsRefusedAndIsNoEvidence) {
  Fork f(std::make_shared<HighCard>());
  const auto [a, b] = commitAndBobReveals(f);
  (void)b;
  const Bytes x = forged(f.sent[a].second, 5);
  for (Match* m : f.all()) {
    f.give(*m, 0);
    EXPECT_EQ(m->receive(kBob, x), Receipt::Refused);
    EXPECT_FALSE(m->outcome());
  }
}

// Every seat rolls at once (chance), three seats.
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

TEST(Double, ADoubleAndAnEndingAtOneIndexGiveTheDouble) {
  // Three seats roll at once; Bob and Carol reveal, Alice commits again, and Bob and Carol end at the reveal index.
  const PlayerId carol{"carol"};
  auto rules = std::make_shared<RollAll>();
  Counting random{1};
  std::vector<PlayerId> people{kAlice, kBob, carol};
  std::vector<std::pair<PlayerId, Bytes>> sent;
  std::vector<Match> seat;
  seat.push_back(std::move(*Match::invite(rules, people, kAlice, {}, seedOf(kAlice), random)));
  const Bytes invitation = seat[0].takeOutbox().front();
  for (size_t k = 1; k < 3; ++k)
    seat.push_back(std::move(*Match::open(invitation, kAlice, rules, people[k], seedOf(people[k]))));
  const auto deliver = [&] {
    for (bool more = true; more;) {
      more = false;
      for (size_t k = 0; k < 3; ++k)
        for (Bytes& b : seat[k].takeOutbox()) {
          sent.emplace_back(people[k], b);
          more = true;
        }
      for (Match& m : seat)
        for (const auto& [from, b] : sent)
          m.receive(from, b);
    }
  };
  ASSERT_TRUE(seat[1].accept());
  ASSERT_TRUE(seat[2].accept());
  deliver();
  ASSERT_TRUE(seat[0].started());
  for (Match& m : seat)
    ASSERT_TRUE(m.commit({}));
  deliver();
  const auto alices = std::find_if(sent.begin(), sent.end(), [](const auto& r) {
    const auto rec = decode(r.second);
    return std::holds_alternative<Move>(*rec) && std::get<Move>(*rec).seat == 0 &&
           std::get<Move>(*rec).action == Action::Commit;
  });
  ASSERT_NE(alices, sent.end());
  const Bytes second = forged(alices->second, 7);
  for (size_t k : {1u, 2u}) {
    ASSERT_TRUE(seat[k].reveal());
    ASSERT_TRUE(seat[k].end());
  }
  deliver();
  sent.emplace_back(kAlice, second);
  for (Match& m : seat) {
    for (const auto& [from, b] : sent)
      m.receive(from, b);
    EXPECT_EQ(m.outcome(), (Outcome{Outcome::Kind::GaveUp, {0}}));
  }
}

// Every seat seals 0 to 9 at once, once; the highest wins. A give-up is scored as a draw naming the seats whose reveals
// were handed, so a test sees them. state: seats, then each seat's choice (10 = none yet)
class SealAll final : public Rules {
public:
  std::string_view game() const override { return "seal-all"; }
  uint32_t version() const override { return 1; }
  size_t maxStateBytes() const override { return 4; }
  Roe<Bytes> start(size_t players, std::span<const uint8_t>, const Digest&) const override {
    if (players != 3)
      return Error("three players");
    return Bytes{3, 10, 10, 10};
  }
  Turn turn(std::span<const uint8_t> s) const override {
    if (s[1] != 10 && s[2] != 10 && s[3] != 10)
      return {};
    return Turn{TurnKind::Sealed, {0, 1, 2}};
  }
  Roe<Bytes> play(std::span<const uint8_t> s, Seat seat, std::span<const uint8_t> m) const override {
    if (seat > 2 || m.size() != 1 || m[0] > 9 || s[1 + seat] != 10)
      return Error("not allowed");
    Bytes next(s.begin(), s.end());
    next[1 + seat] = m[0];
    return next;
  }
  std::optional<Outcome> outcome(std::span<const uint8_t> s) const override {
    if (!turn(s).seats.empty())
      return std::nullopt;
    Seat best = 0;
    for (Seat k = 1; k < 3; ++k)
      if (s[1 + k] > s[1 + best])
        best = k;
    return Outcome{Outcome::Kind::Won, {best}};
  }
  std::optional<Outcome> gaveUp(std::span<const uint8_t>, Seat, std::span<const HeldMove> open) const override {
    Outcome o{Outcome::Kind::Drawn, {}};
    for (const HeldMove& h : open)
      o.seats.push_back(h.seat);
    return o;
  }
};

TEST(Double, ASecondSeatThatDoublesIsNotScoredOnItsChangedChoice) {
  // Three seats seal at once; Bob and Carol reveal, Alice holds back and commits again. Carol, having seen how it came
  // out, seals a changed choice on a second device that never heard her first, and reveals it on that step. Both
  // doubled: Alice, the lower seat, is named, and neither double's moves are handed over, whichever step the log took.
  const PlayerId carol{"carol"};
  auto rules = std::make_shared<SealAll>();
  const std::vector<PlayerId> people{kAlice, kBob, carol};
  int changedReveals = 0;
  for (uint8_t v = 1; v <= 16; ++v) {
    Counting random{v};
    std::vector<std::pair<PlayerId, Bytes>> sent;
    std::vector<Match> seat;
    seat.push_back(std::move(*Match::invite(rules, people, kAlice, {}, seedOf(kAlice), random)));
    const Bytes invitation = seat[0].takeOutbox().front();
    for (size_t k = 1; k < 3; ++k)
      seat.push_back(std::move(*Match::open(invitation, kAlice, rules, people[k], seedOf(people[k]))));
    const auto give = [&](Match& m, size_t skip) {
      for (int pass = 0; pass < 2; ++pass)
        for (size_t i = 0; i < sent.size(); ++i)
          if (i != skip)
            m.receive(sent[i].first, sent[i].second);
    };
    const auto deliver = [&] {
      for (bool more = true; more;) {
        more = false;
        for (size_t k = 0; k < 3; ++k)
          for (Bytes& b : seat[k].takeOutbox()) {
            sent.emplace_back(people[k], b);
            more = true;
          }
        for (Match& m : seat)
          give(m, sent.size());
      }
    };
    ASSERT_TRUE(seat[1].accept());
    ASSERT_TRUE(seat[2].accept());
    deliver();
    ASSERT_TRUE(seat[0].started());
    const uint8_t choice[] = {1, 2, 3};
    for (size_t k = 0; k < 3; ++k)
      ASSERT_TRUE(seat[k].commit(std::span(&choice[k], 1)));
    deliver();
    const size_t carols = sent.size() - 1;
    ASSERT_EQ(sent[carols].first, carol);
    size_t alices = 0;
    for (size_t i = 0; i < sent.size(); ++i)
      if (sent[i].first == kAlice && std::get<Move>(*decode(sent[i].second)).action == Action::Commit)
        alices = i;
    ASSERT_TRUE(seat[1].reveal());
    ASSERT_TRUE(seat[2].reveal());
    deliver();
    // Carol's second device: everything but her first commitment, before Alice's double arrives.
    Match second = std::move(*Match::open(invitation, kAlice, rules, carol, seedOf(carol)));
    give(second, carols);
    const uint8_t nine = 9;
    ASSERT_TRUE(second.commit(std::span(&nine, 1)));
    for (Bytes& b : second.takeOutbox())
      sent.emplace_back(carol, b);
    give(second, carols);
    if (second.due() == Due::Reveal) {
      ++changedReveals;
      ASSERT_TRUE(second.reveal());
      for (Bytes& b : second.takeOutbox())
        sent.emplace_back(carol, b);
    }
    sent.emplace_back(kAlice, forged(sent[alices].second, v));
    for (Match* m : {&seat[0], &seat[1], &seat[2], &second}) {
      give(*m, sent.size());
      EXPECT_EQ(m->outcome(), (Outcome{Outcome::Kind::Drawn, {1}})) << "only Bob's reveal handed, nonce " << int(v);
    }
  }
  EXPECT_EQ(changedReveals, 16) << "Carol's changed choice revealed every time";
}

TEST(Double, ADeviceHoldingItsSeatsCommitmentForTheStepDoesNotSeal) {
  // Alice's first device committed; her second, given that commitment, makes none (it would be a double) and waits.
  Fork f(std::make_shared<HighCard>());
  const uint8_t two = 2, five = 5;
  ASSERT_TRUE(f.a1->commit(std::span(&two, 1)));
  f.take(*f.a1, kAlice);
  Match other = std::move(*Match::open(f.invitation, kAlice, f.rules, kAlice, seedOf(kAlice)));
  f.give(other, 0);
  EXPECT_EQ(other.due(), Due::Nothing);
  EXPECT_FALSE(other.commit(std::span(&five, 1)));
}

// Two seats roll three times; an even value is a point for seat 0, an odd one for seat 1. A give-up loses, or with
// `onPoints` is scored on the points so far (the seat ahead wins). state: rounds, points of seat 0, points of seat 1
class RollPoints final : public Rules {
public:
  explicit RollPoints(bool onPoints) : onPoints_(onPoints) {}
  std::string_view game() const override { return "roll-points"; }
  uint32_t version() const override { return 1; }
  size_t maxStateBytes() const override { return 3; }
  Roe<Bytes> start(size_t players, std::span<const uint8_t>, const Digest&) const override {
    if (players != 2)
      return Error("two players");
    return Bytes{0, 0, 0};
  }
  Turn turn(std::span<const uint8_t> s) const override {
    if (s[0] == 3)
      return {};
    return Turn{TurnKind::Chance, {0, 1}};
  }
  Roe<Bytes> play(std::span<const uint8_t>, Seat, std::span<const uint8_t>) const override { return Error("none"); }
  Roe<Bytes> chance(std::span<const uint8_t> s, const Digest& value) const override {
    Bytes next(s.begin(), s.end());
    ++next[0];
    ++next[value[0] % 2 == 0 ? 1 : 2];
    return next;
  }
  std::optional<Outcome> outcome(std::span<const uint8_t> s) const override {
    if (s[0] != 3)
      return std::nullopt;
    return Outcome{Outcome::Kind::Won, {static_cast<Seat>(s[1] > s[2] ? 0 : 1)}};
  }
  std::optional<Outcome> gaveUp(std::span<const uint8_t> s, Seat, std::span<const HeldMove>) const override {
    if (!onPoints_)
      return std::nullopt;
    if (s[1] == s[2])
      return Outcome{Outcome::Kind::Drawn, {}};
    return Outcome{Outcome::Kind::Won, {static_cast<Seat>(s[1] > s[2] ? 0 : 1)}};
  }

private:
  bool onPoints_;
};

TEST(Double, OnChanceADoublersChosenRollIsInTheStateItsGiveUpIsScoredOn) {
  // Alice commits, Bob's first device commits and reveals: Alice knows Bob's secret, and makes by hand a second
  // commitment whose roll is her point. Bob's second device, holding only the second step, reveals there by itself
  // (chance: any device of his), and so does Alice. That branch has a complete step of reveals, so the log takes it
  // and the state holds the roll Alice chose; the double then stops the match after it, as her give-up. Where giving
  // up loses, she loses. Where the rules score a give-up on points, her chosen roll is in the points: the kit leaves
  // it to the rules' give-up function (pp-specs PL016: a game with chance in play that scores a give-up on points).
  for (const bool onPoints : {false, true}) {
    for (uint8_t v = 1; v <= 8; ++v) {
      Fork f(std::make_shared<RollPoints>(onPoints), v);
      ASSERT_TRUE(f.a1->commit({}));
      const size_t first = f.take(*f.a1, kAlice);
      f.giveOne(*f.b1, first);
      ASSERT_TRUE(f.b1->commit({}));
      const size_t bobs = f.take(*f.b1, kBob);
      ASSERT_TRUE(f.b1->reveal());
      const size_t bobsReveal = f.take(*f.b1, kBob);

      // Alice's pick, from Bob's revealed secret.
      Move commit = std::get<Move>(*decode(f.sent[first].second));
      const Move reveal = std::get<Move>(*decode(f.sent[bobsReveal].second));
      Digest bob{};
      std::copy_n(reveal.payload.begin(), 32, bob.begin());
      const std::array<uint8_t, 8> at{0, 0, 0, 0, 0, 0, 0, static_cast<uint8_t>(commit.index)};
      const uint8_t seat0 = 0;
      Digest mine{};
      for (;; ++mine[0]) {
        Bytes joined(mine.begin(), mine.end());
        joined.insert(joined.end(), bob.begin(), bob.end());
        if (labelledHash(label::kChance, {commit.match.bytes, at, joined})[0] % 2 == 0)
          break;
      }
      const Digest c = labelledHash(label::kCommit, {commit.match.bytes, at, std::span(&seat0, 1), mine, Bytes{}});
      commit.payload.assign(c.begin(), c.end());
      const Bytes second = *encode(commit);
      ASSERT_NE(second, f.sent[first].second);
      f.sent.emplace_back(kAlice, second);
      f.giveOne(*f.b2, f.sent.size() - 1);
      f.giveOne(*f.b2, bobs);
      ASSERT_EQ(f.b2->due(), Due::Reveal);
      ASSERT_TRUE(f.b2->reveal());
      f.take(*f.b2, kBob);
      Move alices = reveal;
      alices.seat = 0;
      alices.previous = stepHashOf(std::vector<MoveHash>{moveHashOf(second), moveHashOf(f.sent[bobs].second)});
      alices.payload.assign(mine.begin(), mine.end());
      f.sent.emplace_back(kAlice, *encode(alices));

      const Outcome expected = onPoints ? Outcome{Outcome::Kind::Won, {0}} : Outcome{Outcome::Kind::GaveUp, {0}};
      for (Match* m : f.all()) {
        f.give(*m, 0);
        EXPECT_EQ(m->length(), 3u) << "stopped after the step of reveals on Alice's branch";
        EXPECT_EQ(m->state(), (Bytes{1, 1, 0})) << "the roll Alice chose";
        EXPECT_EQ(m->outcome(), expected) << (onPoints ? "on points" : "giving up loses");
      }
    }
  }
}

TEST(Double, ADeviceOnAnotherSeedDoesNotCommitForChanceByItself) {
  // The account's key changed on one of Alice's devices: its seed is not the one her seat started with, so it does not
  // commit for chance beside her device on the old seed (which would be a double).
  Fork f(std::make_shared<testing::PlayThenRoll>());
  const uint8_t three = 3;
  ASSERT_TRUE(f.a1->play(std::span(&three, 1)));
  f.take(*f.a1, kAlice);
  Match other = std::move(*Match::open(f.invitation, kAlice, f.rules, kAlice, seedOf(kAlice, 9)));
  for (Match* m : {&*f.b1, &other})
    f.give(*m, 0);
  ASSERT_EQ(f.b1->turn().kind, TurnKind::Chance);
  EXPECT_EQ(other.due(), Due::Stuck);
  EXPECT_FALSE(other.commit({}));
  EXPECT_EQ(f.b1->due(), Due::Commit);
}

} // namespace
} // namespace pp::play
