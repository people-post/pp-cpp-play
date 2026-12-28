// Ending a match (pp-specs PL014, docs/KIT.md § Ending a match): the cases the decision text was tested on, in its
// model, played by the kit. A step a seat does not complete may end the match once two seats end there; the log is
// settled as though no end moves were held, and the lowest standing ending stops it.

#include "play/Match.h"
#include "play/Record.h"
#include "probe.h"
#include "table.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace pp::play {
namespace {

using testing::Counting;
using testing::seedOf;

// Rounds in which every seat moves at once, sealed: a step of commitments and one of reveals each (an open turn names
// one seat, pp-specs PL018); the round given in the options (if any) is the third seat's alone, open. State: players,
// round, the seats moved this round (bits), the solo round.
class Rounds : public Rules {
public:
  static constexpr uint8_t kLast = 30;
  std::string_view game() const override { return "rounds"; }
  uint32_t version() const override { return 1; }
  size_t maxStateBytes() const override { return 4; }
  Roe<Bytes> start(size_t players, std::span<const uint8_t> options, const Digest&) const override {
    return Bytes{static_cast<uint8_t>(players), 1, 0, options.empty() ? uint8_t{0} : options[0]};
  }
  Turn turn(std::span<const uint8_t> s) const override {
    if (s[1] >= kLast)
      return {};
    if (s[1] == s[3])
      return Turn{TurnKind::Open, {2}};
    Turn t{TurnKind::Sealed, {}};
    for (Seat k = 0; k < s[0]; ++k)
      t.seats.push_back(k);
    return t;
  }
  Roe<Bytes> play(std::span<const uint8_t> s, Seat seat, std::span<const uint8_t> move) const override {
    const Turn t = turn(s);
    if (move.size() != 1 || std::find(t.seats.begin(), t.seats.end(), seat) == t.seats.end() || (s[2] >> seat) & 1)
      return Error("not allowed");
    Bytes next(s.begin(), s.end());
    next[2] = static_cast<uint8_t>(next[2] | (1u << seat));
    uint8_t all = 0;
    for (Seat k : t.seats)
      all = static_cast<uint8_t>(all | (1u << k));
    if (next[2] == all) {
      ++next[1];
      next[2] = 0;
    }
    return next;
  }
  std::optional<Outcome> outcome(std::span<const uint8_t> s) const override {
    if (s[1] < kLast)
      return std::nullopt;
    return Outcome{Outcome::Kind::Drawn, {}};
  }
};

// The same, scoring an ending: the seats handed a move win.
class ScoredRounds final : public Rounds {
public:
  std::optional<Outcome> ending(std::span<const uint8_t>, std::span<const HeldMove> open) const override {
    Outcome o{Outcome::Kind::Won, {}};
    for (const HeldMove& m : open)
      o.seats.push_back(m.seat);
    return o;
  }
  // A give-up scores as an ending does.
  std::optional<Outcome> gaveUp(std::span<const uint8_t> state, Seat, std::span<const HeldMove> open) const override {
    return ending(state, open);
  }
};

const PlayerId kCarol{"carol"}, kDave{"dave"};

// A match of `n` seats (Alice, Bob, Carol, Dave), started, one device per seat; records handed by hand.
struct Seats {
  std::shared_ptr<const Rules> rules;
  std::vector<PlayerId> people;
  std::vector<std::pair<PlayerId, Bytes>> sent; // every record, with its sender
  Bytes invitation;
  std::vector<Match> seat; // seat k's device

  explicit Seats(size_t n, std::shared_ptr<const Rules> r = std::make_shared<Rounds>(), Bytes options = {})
      : rules(std::move(r)) {
    people = std::vector<PlayerId>{testing::kAlice, testing::kBob, kCarol, kDave};
    people.resize(n);
    Counting random{1};
    seat.push_back(std::move(*Match::invite(rules, people, people[0], std::move(options), seedOf(people[0]), random)));
    invitation = seat[0].takeOutbox().front();
    for (size_t k = 1; k < n; ++k)
      seat.push_back(fresh(k));
    for (size_t k = 1; k < n; ++k) {
      EXPECT_TRUE(seat[k].accept());
      take(k);
    }
    give(seat[0], 0);
    take(0); // the start
    for (Match& m : seat)
      give(m, 0);
  }
  // Another device of seat k's person, holding nothing but the invitation.
  Match fresh(size_t k) const {
    return std::move(*Match::open(invitation, people[0], rules, people[k], seedOf(people[k])));
  }
  // Seat k's device's outbox, sent; the index in `sent` of the last record.
  size_t take(size_t k) { return take(seat[k], k); }
  size_t take(Match& m, size_t k) {
    for (Bytes& b : m.takeOutbox())
      sent.emplace_back(people[k], std::move(b));
    return sent.size() - 1;
  }
  void give(Match& m, size_t from) {
    for (size_t i = from; i < sent.size(); ++i)
      m.receive(sent[i].first, sent[i].second);
  }
  // Every record to every device; the last record sent when the log had each length.
  std::map<size_t, size_t> upTo;
  void deliver() {
    for (Match& m : seat)
      give(m, 0);
    upTo[seat[0].length()] = sent.size() - 1;
  }
  // The seats in `who` commit to a round (0 each), and everyone is given it; when every seat has, they reveal.
  void round(const std::vector<size_t>& who) {
    for (size_t k : who) {
      EXPECT_TRUE(seat[k].commit(std::vector<uint8_t>{0})) << "seat " << k << " at " << seat[k].length();
      take(k);
    }
    deliver();
    if (who.size() != seat.size())
      return;
    for (size_t k : who) {
      EXPECT_TRUE(seat[k].reveal()) << "seat " << k << " at " << seat[k].length();
      take(k);
    }
    deliver();
  }
  void rounds(size_t count) {
    std::vector<size_t> all(seat.size());
    for (size_t k = 0; k < all.size(); ++k)
      all[k] = k;
    for (size_t i = 0; i < count; ++i)
      round(all);
  }
  // Seat k ends from a fresh device of its person given the records up to `last` in `sent`.
  void endAt(size_t k, size_t last) {
    Match d = fresh(k);
    for (size_t i = 0; i <= last; ++i)
      d.receive(sent[i].first, sent[i].second);
    ASSERT_TRUE(d.end()) << "seat " << k;
    take(d, k);
  }
};

Outcome ended(std::vector<Seat> seats) {
  return Outcome{Outcome::Kind::Ended, std::move(seats)};
}

TEST(Ending, AMatchOfTwoIsNotEndedThisWay) {
  Seats s(2);
  EXPECT_FALSE(s.seat[0].end());
  EXPECT_FALSE(s.seat[0].outcome());
}

TEST(Ending, OneSeatAloneEndsNothing) {
  Seats s(3);
  s.rounds(2);
  ASSERT_TRUE(s.seat[0].end());
  s.take(0);
  s.deliver();
  for (Match& m : s.seat) {
    EXPECT_FALSE(m.outcome());
    EXPECT_EQ(m.length(), 5u);
  }
  EXPECT_FALSE(s.seat[0].end()) << "one end move per seat at an index";
}

TEST(Ending, TwoSeatsEndWhileTheThirdIsMissingAndItsLateMoveCounts) {
  // Three rounds by all; at the fourth, Alice and Bob commit and end, Carol has not committed.
  Seats s(3);
  s.rounds(3);
  s.round({0, 1});
  ASSERT_TRUE(s.seat[0].end());
  const size_t endA = s.take(0);
  s.deliver();
  EXPECT_FALSE(s.seat[0].outcome()) << "one seat alone";
  ASSERT_TRUE(s.seat[1].end());
  const size_t endB = s.take(1);
  s.deliver();
  for (Match& m : s.seat) {
    EXPECT_EQ(m.outcome(), ended({2})) << "the seat with no move held for the step";
    EXPECT_EQ(m.length(), 7u) << "the start and three rounds: the log stops before the open step";
    EXPECT_EQ(m.due(), Due::Nothing);
  }
  EXPECT_FALSE(s.seat[2].commit(std::vector<uint8_t>{0})) << "Carol's device holds the ending: nothing fits";

  // Carol's commitment from a device that has not seen the ending arrives late: it completes the step, which counts.
  Match late = s.fresh(2);
  for (size_t i = 0; i < s.sent.size(); ++i)
    if (i != endA && i != endB)
      late.receive(s.sent[i].first, s.sent[i].second);
  ASSERT_FALSE(late.outcome());
  ASSERT_TRUE(late.commit(std::vector<uint8_t>{0}));
  s.take(late, 2);
  s.deliver();
  for (Match& m : s.seat) {
    EXPECT_EQ(m.outcome(), ended({})) << "an ending above a complete step names no seat";
    EXPECT_EQ(m.length(), 8u);
    EXPECT_EQ(m.state().at(1), 4) << "the fourth round committed, not revealed";
    EXPECT_TRUE(MatchProbe::settlesAsFromZero(m));
  }
}

TEST(Ending, AMatchComesBackOnlyWhenEverySeatPlaysOn) {
  // Carol plays round 5 alone (the solo round, index 9); Alice and Bob end at index 9 before seeing it. Her move stands,
  // the ending stands above it; then the others commit to the next round one at a time, and only when all three have
  // played on does the match come back.
  Seats s(3, std::make_shared<Rounds>(), Bytes{5});
  s.rounds(4);
  ASSERT_EQ(s.seat[2].turn().seats, std::vector<Seat>{2});
  const size_t top = s.sent.size() - 1;
  s.endAt(0, top);
  s.endAt(1, top);
  // Carol's device, not given the end moves, plays her round.
  ASSERT_TRUE(s.seat[2].play(std::vector<uint8_t>{0}));
  const size_t carols = s.take(2);
  // And the next round, on devices that have not seen the end moves: Alice, then Bob, then Carol.
  std::vector<Match> on;
  for (size_t k = 0; k < 3; ++k) {
    on.push_back(s.fresh(k));
    for (size_t i = 0; i <= carols; ++i)
      if (i <= top || i == carols)
        on.back().receive(s.sent[i].first, s.sent[i].second);
    ASSERT_FALSE(on.back().outcome());
  }
  s.give(s.seat[0], 0);
  EXPECT_EQ(s.seat[0].outcome(), ended({})) << "Carol's move counts; the ending stands above it";
  EXPECT_EQ(s.seat[0].length(), 10u);
  for (size_t k = 0; k < 3; ++k) {
    ASSERT_TRUE(on[k].commit(std::vector<uint8_t>{0})) << "seat " << k;
    s.take(on[k], k);
    s.deliver();
    for (Match& m : s.seat) {
      if (k < 2) {
        EXPECT_EQ(m.outcome(), ended({})) << "after seat " << k << " played on";
        EXPECT_EQ(m.length(), 10u);
      } else {
        EXPECT_FALSE(m.outcome()) << "every seat played on: the match came back";
        EXPECT_EQ(m.length(), 11u);
      }
    }
  }
}

TEST(Ending, EndMovesAfterNoStepOrInAnotherStateEndNothing) {
  // Alice makes four end moves at the open index whose `previous` names no step anyone holds, and four whose state is
  // not the log's, then her real one. A device holds every one (pp-specs PL018), in either order: those after no step
  // held may yet follow one, those in another state never fit there. Only the real one ends, with Bob's.
  Seats s(3);
  s.rounds(2);
  const uint64_t k = s.seat[0].length();
  std::vector<Bytes> sham;
  for (uint8_t v = 1; v <= 8; ++v) {
    Move m;
    m.match = s.seat[0].id();
    m.index = k;
    m.seat = 0;
    m.action = Action::End;
    m.previous.bytes.fill(v);
    m.state.bytes.fill(v);
    if (v > 4) // after the real step, in another state
      m.previous = MatchProbe::logAt(s.seat[0], k - 1);
    sham.push_back(*encode(m));
  }
  ASSERT_TRUE(s.seat[0].end());
  const Bytes real = s.seat[0].takeOutbox().front();
  ASSERT_TRUE(s.seat[1].end());
  const Bytes bobs = s.seat[1].takeOutbox().front();
  Match x = s.fresh(2), y = s.fresh(2);
  s.give(x, 0);
  s.give(y, 0);
  for (size_t i = 0; i < sham.size(); ++i) {
    const Receipt r = x.receive(testing::kAlice, sham[i]);
    if (i < 4)
      EXPECT_NE(r, Receipt::Refused) << i;
    else
      EXPECT_EQ(r, Receipt::Refused) << i;
  }
  x.receive(testing::kAlice, real);
  y.receive(testing::kAlice, real);
  for (const Bytes& b : sham)
    y.receive(testing::kAlice, b);
  for (Match* m : {&x, &y}) {
    EXPECT_FALSE(m->outcome()) << "one seat alone";
    m->receive(testing::kBob, bobs);
    EXPECT_EQ(m->outcome(), ended({0, 1, 2}));
  }
}

TEST(Ending, AnEndMoveAfterAStepNotYetHeldCountsOnceTheStepArrives) {
  // An end move that comes before the step it follows is held (pp-specs PL018), and counts once that step arrives.
  Seats s(3);
  s.rounds(2);
  const size_t before = s.sent.size() - 1;
  s.rounds(1);
  ASSERT_TRUE(s.seat[0].end());
  const size_t a = s.take(0);
  ASSERT_TRUE(s.seat[1].end());
  const size_t b = s.take(1);
  Match d = s.fresh(2);
  for (size_t i = 0; i <= before; ++i)
    d.receive(s.sent[i].first, s.sent[i].second);
  EXPECT_EQ(d.receive(s.sent[a].first, s.sent[a].second), Receipt::Held);
  EXPECT_EQ(d.receive(s.sent[b].first, s.sent[b].second), Receipt::Held);
  EXPECT_FALSE(d.outcome());
  for (size_t i = before + 1; i < a; ++i)
    d.receive(s.sent[i].first, s.sent[i].second);
  EXPECT_EQ(d.outcome(), ended({0, 1, 2}));
  EXPECT_EQ(d.length(), 7u);
}

TEST(Ending, AnEndingUnderStepsEverySeatBuiltIsVoid) {
  Seats s(3);
  s.rounds(2);
  const size_t two = s.sent.size() - 1;
  s.rounds(5);
  s.endAt(0, two);
  s.endAt(1, two);
  s.deliver();
  for (Match& m : s.seat) {
    EXPECT_FALSE(m.outcome());
    EXPECT_EQ(m.length(), 15u);
  }
}

TEST(Ending, EndingAtTheLastCompleteStepOrTheOpenOneGivesTheSameLog) {
  // All three play rounds 1-4 (index 8 holds round 4's reveals); Alice and Bob commit to the fifth, Carol does not.
  // Ending at index 8 (the last complete step) or at 9 (the open one) stops the log at the same place; at 7 it is
  // void, every seat having played step 8.
  for (const size_t at : {7u, 8u, 9u}) {
    Seats s(3);
    s.rounds(4);
    s.round({0, 1});
    const size_t last = s.upTo.at(at);
    s.endAt(0, last);
    s.endAt(1, last);
    s.deliver();
    for (Match& m : s.seat) {
      EXPECT_EQ(m.length(), 9u) << "ending at " << at;
      EXPECT_EQ(m.state().at(1), 5) << "four rounds played";
      if (at == 7)
        EXPECT_FALSE(m.outcome());
      else
        EXPECT_EQ(m.outcome(), at == 8 ? ended({}) : ended({2})) << "ending at " << at;
    }
  }
}

TEST(Ending, OfTwoEndingsTheLowerStopsUnlessEverySeatPlayedOnAboveIt) {
  // Four seats. Rounds 1-4 by all; Alice, Bob and Carol commit to the fifth, Dave does not. Alice and Bob end at the
  // open step (9). Carol and Dave end lower: at 8, where nobody built a complete step above, it stops the match; at 7,
  // where all four played step 8, it is void and the higher ending stops it.
  for (const size_t lower : {7u, 8u}) {
    Seats s(4);
    s.rounds(4);
    s.round({0, 1, 2});
    ASSERT_TRUE(s.seat[0].end());
    s.take(0);
    ASSERT_TRUE(s.seat[1].end());
    s.take(1);
    const size_t last = s.upTo.at(lower);
    s.endAt(2, last);
    s.endAt(3, last);
    s.deliver();
    for (Match& m : s.seat) {
      EXPECT_EQ(m.length(), 9u) << "lower at " << lower;
      EXPECT_EQ(m.outcome(), lower == 8 ? ended({}) : ended({3})) << "lower at " << lower;
    }
  }
}

TEST(Ending, AGiveUpAndAnEndingAtOneIndexGiveTheSameLogInEveryOrder) {
  // Three rounds by all; at the fourth, Carol gives up while Alice and Bob end. The give-up is a step of one and
  // counts; the match ends there whichever came first.
  Seats s(3);
  s.rounds(3);
  ASSERT_TRUE(s.seat[0].end());
  const size_t a = s.take(0);
  ASSERT_TRUE(s.seat[1].end());
  const size_t b = s.take(1);
  ASSERT_TRUE(s.seat[2].giveUp());
  const size_t c = s.take(2);
  std::vector<size_t> order{a, b, c};
  std::sort(order.begin(), order.end());
  do {
    Match d = s.fresh(0);
    for (size_t i = 0; i < a; ++i)
      d.receive(s.sent[i].first, s.sent[i].second);
    for (size_t i : order)
      d.receive(s.sent[i].first, s.sent[i].second);
    EXPECT_EQ(d.outcome(), (Outcome{Outcome::Kind::GaveUp, {2}}));
    EXPECT_EQ(d.length(), 8u);
    EXPECT_TRUE(MatchProbe::settlesAsFromZero(d));
  } while (std::next_permutation(order.begin(), order.end()));
}

TEST(Ending, TheRulesAreHandedTheSameMovesOnEveryDeviceOnceTheRecordsAreGivenAgain) {
  // Four seats; at the fifth round Alice and Bob commit and end, Carol commits, Dave does not. Two devices hold
  // different parts of the open step first; given every record, both hand the rules Alice's, Bob's and Carol's
  // commitments. Dave's late one completes the step: the rules are handed nothing, the step having been played.
  Seats s(4, std::make_shared<ScoredRounds>());
  s.rounds(4);
  const size_t top = s.sent.size() - 1;
  for (size_t k : {0u, 1u, 2u}) {
    ASSERT_TRUE(s.seat[k].commit(std::vector<uint8_t>{0}));
    s.take(k);
  }
  for (size_t k : {0u, 1u}) {
    ASSERT_TRUE(s.seat[k].end());
    s.take(k);
  }
  const size_t last = s.sent.size() - 1;
  Match x = s.fresh(3), y = s.fresh(3);
  for (size_t i = 0; i <= top; ++i) {
    x.receive(s.sent[i].first, s.sent[i].second);
    y.receive(s.sent[i].first, s.sent[i].second);
  }
  for (size_t i = top + 1; i <= last; ++i) {
    const bool carols = s.sent[i].first == kCarol;
    (carols ? x : y).receive(s.sent[i].first, s.sent[i].second);
  }
  EXPECT_EQ(y.outcome(), (Outcome{Outcome::Kind::Won, {0, 1}})) << "y holds Alice's and Bob's moves";
  EXPECT_FALSE(x.outcome()) << "x holds no end move";
  s.give(x, 0);
  s.give(y, 0);
  for (Match* m : {&x, &y})
    EXPECT_EQ(m->outcome(), (Outcome{Outcome::Kind::Won, {0, 1, 2}}));
  ASSERT_TRUE(s.seat[3].commit(std::vector<uint8_t>{0}));
  s.take(3);
  s.give(x, 0);
  s.give(y, 0);
  for (Match* m : {&x, &y}) {
    EXPECT_EQ(m->outcome(), (Outcome{Outcome::Kind::Won, {}})) << "the step is played: nothing handed";
    EXPECT_EQ(m->length(), 10u);
  }
}

TEST(Ending, AGiveUpIsScoredByTheRulesFromTheMovesHeldForTheStepItStoodOver) {
  // pp-specs PL012: what giving up does is the rules'. Alice and Bob commit to the third round, Carol gives up instead
  // of answering: a game that scores a give-up as an ending is handed Alice's and Bob's moves; one that says nothing ends
  // the match naming Carol.
  for (const bool scored : {false, true}) {
    Seats s(3, scored ? std::shared_ptr<const Rules>(std::make_shared<ScoredRounds>()) : std::make_shared<Rounds>());
    s.rounds(2);
    s.round({0, 1});
    ASSERT_TRUE(s.seat[2].giveUp());
    s.take(2);
    s.deliver();
    for (Match& m : s.seat) {
      const Outcome expected = scored ? Outcome{Outcome::Kind::Won, {0, 1}} : Outcome{Outcome::Kind::GaveUp, {2}};
      EXPECT_EQ(m.outcome(), expected);
      EXPECT_EQ(m.length(), 6u);
      EXPECT_TRUE(MatchProbe::settlesAsFromZero(m));
    }
  }
}

} // namespace
} // namespace pp::play
