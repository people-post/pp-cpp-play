// Every record held (pp-specs PL018), and the cases that settle the order of what is held: a move another seat built
// on through the seat's own next move, an ending read on the settled branch, the come-back rule at a fork under an
// ending, the change of seat into a step (P1), and the one change in two seats, a seat's own offer or give-up losing
// to the other seat's answer at the same index and being made again.
//
// Each case is given to a device in every order of its records, or in the orders that matter, and must settle the
// same.

#include "play/Match.h"
#include "play/Hash.h"
#include "play/games/FourInARow.h"
#include "fork.h"
#include "games.h"
#include "probe.h"
#include "table.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <vector>

namespace pp::play {
namespace {

using testing::kAlice;
using testing::kBob;
using testing::matchOf;
using testing::Table;

using Records = std::vector<std::pair<PlayerId, Bytes>>;

Match aDeviceOf(const Table& t, const PlayerId& person) {
  auto m = Match::open(t.invitation, kAlice, t.rules, person, testing::seedOf(person));
  EXPECT_TRUE(m);
  for (const auto& [from, bytes] : t.sent)
    m->receive(from, bytes);
  return std::move(*m);
}

// Four in a row. Seat P plays at index i (its move `real`, the highest hash of seven), then P offers a draw at i+1 (a
// step of one, on its own move), and Q plays at i+2 on the offer. `flood` holds four more moves of P at i, each a lower
// hash.
struct Chain {
  Table t;
  PlayerId p, q;
  uint64_t i = 0;
  Bytes real, offer, answer;
  std::vector<Bytes> flood;
};

Chain aChain() {
  Chain c{testing::aStartedMatch(std::make_shared<games::FourInARow>())};
  const Seat seat = matchOf(c.t, 0).turn().seats.at(0);
  c.p = matchOf(c.t, 0).invitation().players[seat];
  c.q = c.p == kAlice ? kBob : kAlice;
  c.i = matchOf(c.t, 0).length();
  std::vector<std::pair<MoveHash, Bytes>> plays;
  for (uint8_t column = 0; column < 7; ++column) {
    Match d = aDeviceOf(c.t, c.p);
    EXPECT_TRUE(d.play(std::span(&column, 1)));
    Bytes b = d.takeOutbox().back();
    plays.emplace_back(moveHashOf(b), b);
  }
  std::sort(plays.begin(), plays.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
  c.real = plays.back().second;
  for (size_t k = 0; k < 4; ++k)
    c.flood.push_back(plays[k].second);
  Match dp = aDeviceOf(c.t, c.p);
  dp.receive(c.p, c.real);
  EXPECT_TRUE(dp.offerDraw());
  c.offer = dp.takeOutbox().back();
  Match dq = aDeviceOf(c.t, c.q);
  dq.receive(c.p, c.real);
  dq.receive(c.p, c.offer);
  const uint8_t three = 3;
  EXPECT_TRUE(dq.play(std::span(&three, 1)));
  c.answer = dq.takeOutbox().back();
  return c;
}

// A device of `person` given `records` in that order, then again, pass after pass, until a pass brings nothing new.
Match given(const Chain& c, const PlayerId& person, const Records& records) {
  Match m = aDeviceOf(c.t, person);
  for (int pass = 0; pass < 64; ++pass) {
    bool fresh = false;
    for (const auto& [from, b] : records) {
      const Receipt r = m.receive(from, b);
      fresh = fresh || r == Receipt::Taken || r == Receipt::Kept || r == Receipt::Held || r == Receipt::OutOfStep;
    }
    if (!fresh)
      break;
  }
  return m;
}

TEST(Held, AMoveTheOtherSeatBuiltOnThroughTheSeatsOwnNextMoveStandsWhateverTheOrder) {
  // Q's answer names P's offer, not P's move at i; it is built on all the same, through P's own step.
  const Chain c = aChain();
  Records floodLast{{c.p, c.real}, {c.p, c.offer}, {c.q, c.answer}};
  Records floodFirst;
  for (const Bytes& f : c.flood) {
    floodLast.emplace_back(c.p, f);
    floodFirst.emplace_back(c.p, f);
  }
  floodFirst.insert(floodFirst.end(), floodLast.begin(), floodLast.begin() + 3);
  for (const Records& records : {floodLast, floodFirst}) {
    const Match m = given(c, c.q, records);
    EXPECT_EQ(m.length(), c.i + 3);
    EXPECT_EQ(MatchProbe::logAt(m, c.i), moveHashOf(c.real));
  }
}

// A game with no end for 3 or 4 seats: each seat in turn adds 1 to 9 to a count.
class CountBy final : public Rules {
public:
  std::string_view game() const override { return "count-by"; }
  uint32_t version() const override { return 1; }
  size_t maxStateBytes() const override { return 4; }
  Roe<Bytes> start(size_t players, std::span<const uint8_t>, const Digest&) const override {
    if (players != 3 && players != 4)
      return Error("three or four players");
    return Bytes{0, 0, 0, static_cast<uint8_t>(players)};
  }
  Turn turn(std::span<const uint8_t> s) const override { return Turn{TurnKind::Open, {s[2]}}; }
  Roe<Bytes> play(std::span<const uint8_t> s, Seat seat, std::span<const uint8_t> move) const override {
    if (seat != s[2] || move.size() != 1 || move[0] < 1 || move[0] > 9)
      return Error("not allowed");
    const unsigned n = (unsigned{s[0]} << 8 | s[1]) + move[0];
    return Bytes{static_cast<uint8_t>(n >> 8), static_cast<uint8_t>(n), static_cast<uint8_t>((seat + 1) % s[3]), s[3]};
  }
  std::optional<Outcome> outcome(std::span<const uint8_t>) const override { return std::nullopt; }
};

// Three (or four) seats of CountBy; seat 0 plays at index i (`real`, the highest hash of nine), and `ends` holds the end
// moves of seats 1 and 2 on it, at i+1. `flood` holds four more moves of seat 0 at i, each a lower hash.
struct Ended {
  std::shared_ptr<const Rules> rules = std::make_shared<CountBy>();
  std::vector<PlayerId> people{PlayerId{"zero"}, PlayerId{"one"}, PlayerId{"two"}};
  Bytes invitation;
  Records sent;
  Bytes real;
  std::vector<Bytes> flood, ends;

  Match device(const PlayerId& person) const {
    auto m = Match::open(invitation, people[0], rules, person, testing::seedOf(person));
    EXPECT_TRUE(m);
    for (const auto& [from, b] : sent)
      m->receive(from, b);
    return std::move(*m);
  }
  void post(const PlayerId& person, Match& m) {
    for (Bytes& b : m.takeOutbox())
      sent.emplace_back(person, std::move(b));
  }
};

Ended anEnding(size_t players = 3) {
  Ended e;
  if (players == 4)
    e.people.emplace_back("three");
  testing::Counting random{1};
  Match inviter = std::move(*Match::invite(e.rules, e.people, e.people[0], {}, testing::seedOf(e.people[0]), random));
  e.invitation = inviter.takeOutbox().front();
  for (size_t k = 1; k < players; ++k) {
    Match m = e.device(e.people[k]);
    EXPECT_TRUE(m.accept());
    e.post(e.people[k], m);
  }
  Match zero = e.device(e.people[0]);
  e.post(e.people[0], zero); // the start
  for (;;) {                 // until it is seat 0's turn
    Match probe = e.device(e.people[0]);
    const Seat s = probe.turn().seats.at(0);
    if (s == 0)
      break;
    Match m = e.device(e.people[s]);
    const uint8_t one = 1;
    EXPECT_TRUE(m.play(std::span(&one, 1)));
    e.post(e.people[s], m);
  }
  std::vector<std::pair<MoveHash, Bytes>> plays;
  for (uint8_t n = 1; n <= 9; ++n) {
    Match d = e.device(e.people[0]);
    EXPECT_TRUE(d.play(std::span(&n, 1)));
    Bytes b = d.takeOutbox().back();
    plays.emplace_back(moveHashOf(b), b);
  }
  std::sort(plays.begin(), plays.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
  e.real = plays.back().second;
  for (size_t k = 0; k < 4; ++k)
    e.flood.push_back(plays[k].second);
  e.sent.emplace_back(e.people[0], e.real);
  for (size_t k = 1; k < 3; ++k) {
    Match m = e.device(e.people[k]);
    EXPECT_TRUE(m.end());
    e.ends.push_back(m.takeOutbox().back());
  }
  return e;
}

TEST(Held, ASeatsOwnForksUnderAnEndingTheOthersMadeOnItsMoveLeaveTheEndingStanding) {
  // The forks are steps of seat 0 alone: no branch of them holds every seat, so the ended branch stays.
  const Ended e = anEnding();
  Match m = e.device(e.people[2]);
  for (size_t k = 0; k < 2; ++k)
    m.receive(e.people[k + 1], e.ends[k]);
  ASSERT_TRUE(m.outcome());
  const uint64_t length = m.length();
  for (const Bytes& f : e.flood)
    EXPECT_EQ(m.receive(e.people[0], f), Receipt::Kept);
  EXPECT_TRUE(m.outcome());
  EXPECT_EQ(m.length(), length);
  EXPECT_EQ(MatchProbe::logAt(m, length - 1), moveHashOf(e.real));
  EXPECT_TRUE(MatchProbe::settlesAsFromZero(m));
}

TEST(Held, AThirdSeatsMovesOnTheForksDoNotTakeTheStepOfAnAnswer) {
  // Seat 0 plays at i, seat 1 answers at i+1. Seat 0 sends four more moves at i with lower hashes, and seat 2 a move at
  // i+1 on each, out of turn: held, but none fits, so none weighs, and the answer keeps its step.
  const Ended e = anEnding();
  Match one = e.device(e.people[1]);
  const uint8_t two = 2;
  ASSERT_TRUE(one.play(std::span(&two, 1)));
  const Bytes answer = one.takeOutbox().back();
  std::vector<Bytes> others;
  for (const Bytes& f : e.flood) {
    Move m = std::get<Move>(*decode(answer));
    m.seat = 2;
    m.previous = moveHashOf(f);
    others.push_back(*encode(m));
  }
  Match m = e.device(e.people[1]);
  m.receive(e.people[1], answer);
  const uint64_t length = m.length();
  for (size_t k = 0; k < 4; ++k) {
    EXPECT_NE(m.receive(e.people[2], others[k]), Receipt::Refused);
    EXPECT_NE(m.receive(e.people[0], e.flood[k]), Receipt::Refused);
  }
  EXPECT_EQ(m.length(), length);
  EXPECT_EQ(MatchProbe::logAt(m, length - 1), moveHashOf(answer));
  EXPECT_TRUE(MatchProbe::settlesAsFromZero(m));
}

// Seat 0 plays `real` at i and seat 1 (to move at i+1) answers it; with `thirdToo`, seat 2 then plays on the answer.
// Seat 0 forks with a lower hash, and seats 0 and 2 end the match on the fork. Every order of those records is given to
// a device of seat 1; `check` reads each.
template <typename Check>
size_t answeredFork(bool thirdToo, Check check) {
  Ended e = anEnding();
  const Bytes fork = e.flood[0];
  Match one = e.device(e.people[1]);
  const uint8_t two = 2;
  EXPECT_TRUE(one.play(std::span(&two, 1)));
  const Bytes answer = one.takeOutbox().back();
  Records records{{e.people[1], answer}, {e.people[0], fork}};
  if (thirdToo) {
    Match third = e.device(e.people[2]);
    third.receive(e.people[1], answer);
    EXPECT_TRUE(third.play(std::span(&two, 1)));
    records.emplace_back(e.people[2], third.takeOutbox().back());
  }
  for (size_t k : {size_t{0}, size_t{2}}) {
    Ended on = e;
    on.sent.pop_back(); // without `real`
    on.sent.emplace_back(e.people[0], fork);
    Match m = on.device(e.people[k]);
    EXPECT_TRUE(m.end());
    records.emplace_back(e.people[k], m.takeOutbox().back());
  }
  std::sort(records.begin(), records.end());
  size_t orders = 0;
  do {
    Match m = e.device(e.people[1]);
    for (const auto& [from, b] : records)
      m.receive(from, b);
    check(m, e, fork, orders);
    ++orders;
  } while (std::next_permutation(records.begin(), records.end()));
  return orders;
}

TEST(Held, AnEndingOnAForkStandsOverABranchNotEverySeatPlayed) {
  // The come-back rule's cost: the answered branch holds moves of seats 0 and 1 only, so it does not bring the match
  // back; the ending stands, seat 1's answer is dropped and seat 0's move at i is its fork, in every order.
  const size_t orders = answeredFork(false, [](const Match& m, const Ended&, const Bytes& fork, size_t order) {
    EXPECT_TRUE(m.outcome()) << "order " << order;
    EXPECT_EQ(MatchProbe::logAt(m, m.length() - 1), moveHashOf(fork)) << "order " << order;
  });
  EXPECT_EQ(orders, 24u);
}

TEST(Held, ABranchEverySeatPlayedOnComesBackOverAnEndingOnAFork) {
  // Seat 2 plays on seat 1's answer too: every seat has a move on that branch, so the match comes back on it.
  const size_t orders = answeredFork(true, [](const Match& m, const Ended& e, const Bytes&, size_t order) {
    EXPECT_FALSE(m.outcome()) << "order " << order;
    EXPECT_EQ(MatchProbe::logAt(m, m.length() - 3), moveHashOf(e.real)) << "order " << order;
  });
  EXPECT_EQ(orders, 120u);
}

// Seat 0 plays `real` at i, offers a draw at i+1 (a step of one on its own move), and seats 1 and 2 end the match on
// the offer, at i+2.
struct OnOffer {
  Ended e;
  Bytes offer;
  std::vector<Bytes> ends;
};

OnOffer anEndingOnTheOffer(size_t players) {
  OnOffer o{anEnding(players), {}, {}};
  Match zero = o.e.device(o.e.people[0]);
  EXPECT_TRUE(zero.offerDraw());
  o.offer = zero.takeOutbox().back();
  o.e.sent.emplace_back(o.e.people[0], o.offer);
  for (size_t k = 1; k < 3; ++k) {
    Match m = o.e.device(o.e.people[k]);
    EXPECT_TRUE(m.end());
    o.ends.push_back(m.takeOutbox().back());
  }
  return o;
}

TEST(Held, AnEndingOnTheSettledBranchStandsThroughTheSeatsOwnOfferInEveryOrder) {
  // The ending names the offer, not `real`, and seat 0's forks at i weigh what `real` and the offer weigh: the ending
  // is read on the branch the match settles on, so the forks do not void it.
  const OnOffer o = anEndingOnTheOffer(3);
  Records records{{o.e.people[1], o.ends[0]}, {o.e.people[2], o.ends[1]}};
  for (size_t k = 0; k < 4; ++k)
    records.emplace_back(o.e.people[0], o.e.flood[k]);
  std::sort(records.begin(), records.end());
  size_t orders = 0;
  std::optional<uint64_t> length;
  do {
    Match m = o.e.device(o.e.people[1]);
    for (const auto& [from, b] : records)
      m.receive(from, b);
    EXPECT_TRUE(m.outcome()) << "order " << orders;
    EXPECT_EQ(MatchProbe::logAt(m, m.length() - 2), moveHashOf(o.e.real)) << "order " << orders;
    if (!length)
      length = m.length();
    EXPECT_EQ(m.length(), *length) << "order " << orders;
    ++orders;
  } while (std::next_permutation(records.begin(), records.end()));
  EXPECT_EQ(orders, 720u);
}

TEST(Held, OfTwoEndedBranchesTheHashDecidesAndTheMatchStaysEnded) {
  // Four seats: seats 1 and 2 end on seat 0's offer above `real`; seats 0 and 3 end on seat 0's fork at i. Both branches
  // hold an ending, the hash decides between seat 0's two moves, and the match stays ended in every order.
  const OnOffer o = anEndingOnTheOffer(4);
  const Bytes fork = o.e.flood[0];
  Records records{{o.e.people[1], o.ends[0]}, {o.e.people[2], o.ends[1]}, {o.e.people[0], fork}};
  for (size_t k : {size_t{0}, size_t{3}}) {
    Ended on = o.e;
    on.sent.pop_back(); // without the offer
    on.sent.pop_back(); // without `real`
    on.sent.emplace_back(o.e.people[0], fork);
    Match m = on.device(o.e.people[k]);
    EXPECT_TRUE(m.end());
    records.emplace_back(o.e.people[k], m.takeOutbox().back());
  }
  std::sort(records.begin(), records.end());
  size_t orders = 0;
  do {
    Match m = o.e.device(o.e.people[3]);
    for (const auto& [from, b] : records)
      m.receive(from, b);
    EXPECT_TRUE(m.outcome()) << "order " << orders;
    EXPECT_EQ(MatchProbe::logAt(m, m.length() - 1), moveHashOf(fork)) << "the lower hash, order " << orders;
    ++orders;
  } while (std::next_permutation(records.begin(), records.end()));
  EXPECT_EQ(orders, 120u);
}

TEST(Held, TwoSeatsOfThreeTakeBackTheThirdsMoveWithAnOfferAndAnAcceptance) {
  // Open (docs/KIT.md): in a ring of three, A plays `real` at i, B and C answer. A and B fork (A's lower hash at i, B's
  // move on it), then A offers a draw and B accepts (one acceptance, not the draw). The offer and the acceptance each
  // count a change of seat: A, B, A, B weighs 3 against A, B, C's 2, and the fork stands.
  Ended e = anEnding();
  const Bytes fork = e.flood[0];
  const auto play = [](Ended& at, size_t seat, uint8_t n) {
    Match m = at.device(at.people[seat]);
    EXPECT_TRUE(m.play(std::span(&n, 1)));
    at.post(at.people[seat], m);
  };
  play(e, 1, 2);
  play(e, 2, 3);
  Ended f = e;
  f.sent.resize(f.sent.size() - 3); // without real and the two answers
  f.sent.emplace_back(f.people[0], fork);
  play(f, 1, 4);
  Match a = f.device(f.people[0]);
  ASSERT_TRUE(a.offerDraw());
  f.post(f.people[0], a);
  Match b = f.device(f.people[1]);
  ASSERT_TRUE(b.acceptDraw());
  f.post(f.people[1], b);
  Match c = e.device(e.people[2]);
  for (size_t k = e.sent.size() - 3; k < f.sent.size(); ++k)
    c.receive(f.sent[k].first, f.sent[k].second);
  EXPECT_EQ(MatchProbe::logAt(c, c.length() - 1), moveHashOf(f.sent.back().second));
  EXPECT_FALSE(c.outcome());
}

TEST(Held, AnAgreedDrawHoldsAgainstAFork) {
  // Two seats: P plays `real` at i, Q offers a draw on it, P accepts: drawn. P then forks at i with a lower hash; the
  // offer and the acceptance count changes of seat, so the drawn branch outweighs the fork.
  const Chain c = aChain();
  Match dq = aDeviceOf(c.t, c.q);
  dq.receive(c.p, c.real);
  ASSERT_TRUE(dq.offerDraw());
  const Bytes offer = dq.takeOutbox().back();
  Match dp = aDeviceOf(c.t, c.p);
  dp.receive(c.p, c.real);
  dp.receive(c.q, offer);
  ASSERT_TRUE(dp.acceptDraw());
  const Bytes accept = dp.takeOutbox().back();
  Match m = aDeviceOf(c.t, c.q);
  m.receive(c.p, c.real);
  m.receive(c.q, offer);
  m.receive(c.p, accept);
  ASSERT_TRUE(m.outcome());
  m.receive(c.p, c.flood[0]);
  ASSERT_TRUE(m.outcome());
  EXPECT_EQ(m.outcome()->kind, Outcome::Kind::Drawn);
}

TEST(Held, TheOtherSeatsOfferClosesTheWindowOnAMove) {
  // Two seats: P plays `real`, Q offers a draw on it (no move of its own), and P then sends a lower-hash fork. The
  // offer is a change of seat into its step (P1), so `real` stands.
  const Chain c = aChain();
  Match dq = aDeviceOf(c.t, c.q);
  dq.receive(c.p, c.real);
  ASSERT_TRUE(dq.offerDraw());
  const Bytes offer = dq.takeOutbox().back();
  Match m = aDeviceOf(c.t, c.q);
  m.receive(c.p, c.real);
  m.receive(c.q, offer);
  m.receive(c.p, c.flood[0]);
  EXPECT_EQ(MatchProbe::logAt(m, c.i), moveHashOf(c.real));
  EXPECT_EQ(m.drawOffer(), std::get<Move>(*decode(offer)).seat);
}

// Two seats, the one change PL018 makes there: P plays `real` at i; at i+1 P's own give-up (or draw offer) on it and
// Q's answer. The answer is a change of seat into its step, P's own move is not, so the answer stands, and P's device
// makes its give-up (offer) again at i+2, on the answer. Every order of the four records settles the same; `check`
// reads each device.
template <typename Check>
void ownMoveLosesToTheAnswerAndIsMadeAgain(bool giveUp, Check check) {
  const Chain c = aChain();
  Match dp = aDeviceOf(c.t, c.p);
  dp.receive(c.p, c.real);
  ASSERT_TRUE(giveUp ? dp.giveUp() : dp.offerDraw());
  const Bytes own = dp.takeOutbox().back();
  // Q's answer with a higher hash than P's own move, so the hash alone would put P's move on the log.
  std::optional<Bytes> answer;
  for (uint8_t column = 0; column < 7 && !answer; ++column) {
    Match dq = aDeviceOf(c.t, c.q);
    dq.receive(c.p, c.real);
    EXPECT_TRUE(dq.play(std::span(&column, 1)));
    Bytes b = dq.takeOutbox().back();
    if (moveHashOf(own) < moveHashOf(b))
      answer = b;
  }
  ASSERT_TRUE(answer) << "no column's answer has a higher hash";
  dp.receive(c.q, *answer);
  EXPECT_EQ(MatchProbe::logAt(dp, c.i + 1), moveHashOf(*answer)) << "the answer stands";
  const auto out = dp.takeOutbox();
  ASSERT_EQ(out.size(), 1u) << "P's device makes its move again";
  const Bytes again = out.back();
  const auto record = decode(again);
  ASSERT_TRUE(record && std::holds_alternative<Move>(*record));
  EXPECT_EQ(std::get<Move>(*record).index, c.i + 2);
  Records records{{c.p, c.real}, {c.p, own}, {c.q, *answer}, {c.p, again}};
  std::sort(records.begin(), records.end());
  size_t orders = 0;
  do {
    Match m = aDeviceOf(c.t, orders % 2 ? c.p : c.q);
    for (const auto& [from, b] : records)
      m.receive(from, b);
    EXPECT_EQ(MatchProbe::logAt(m, c.i + 1), moveHashOf(*answer)) << "order " << orders;
    EXPECT_EQ(MatchProbe::logAt(m, c.i + 2), moveHashOf(again)) << "order " << orders;
    check(m, std::get<Move>(*record).seat, orders);
    ++orders;
  } while (std::next_permutation(records.begin(), records.end()));
  EXPECT_EQ(orders, 24u);
}

TEST(Held, TwoSeatsAGiveUpOnItsOwnMoveLosesToTheAnswerAndIsMadeAgain) {
  ownMoveLosesToTheAnswerAndIsMadeAgain(true, [](const Match& m, Seat, size_t order) {
    ASSERT_TRUE(m.outcome()) << "order " << order;
    EXPECT_EQ(m.outcome()->kind, Outcome::Kind::GaveUp) << "order " << order;
  });
}

TEST(Held, TwoSeatsAnOfferOnItsOwnMoveLosesToTheAnswerAndIsMadeAgain) {
  ownMoveLosesToTheAnswerAndIsMadeAgain(false, [](const Match& m, Seat p, size_t order) {
    EXPECT_FALSE(m.outcome()) << "order " << order;
    EXPECT_EQ(m.drawOffer(), p) << "the offer stands, on the answer, order " << order;
  });
}

TEST(Held, AnOfferMadeAgainAfterLosingItsIndexCountsOnce) {
  // An offer takes indices outside the turn (docs/FORMAT.md § Limits), counted along the steps the match settled on:
  // the offer that lost its index to the answer is not on them, and the one made again is counted once.
  ownMoveLosesToTheAnswerAndIsMadeAgain(false, [](const Match& m, Seat p, size_t order) {
    EXPECT_EQ(MatchProbe::asideOf(m, p), 1u) << "order " << order;
  });
}

// Three seats; seat 0 first; each move names the seat that moves next (any other seat). No end.
class Choose final : public Rules {
public:
  std::string_view game() const override { return "choose"; }
  uint32_t version() const override { return 1; }
  size_t maxStateBytes() const override { return 2; }
  Roe<Bytes> start(size_t players, std::span<const uint8_t>, const Digest&) const override {
    if (players != 3)
      return Error("three players");
    return Bytes{0, 0};
  }
  Turn turn(std::span<const uint8_t> s) const override { return Turn{TurnKind::Open, {s[1]}}; }
  Roe<Bytes> play(std::span<const uint8_t> s, Seat seat, std::span<const uint8_t> move) const override {
    if (seat != s[1] || move.size() != 1 || move[0] > 2 || move[0] == seat)
      return Error("not allowed");
    return Bytes{static_cast<uint8_t>(s[0] + 1), move[0]};
  }
  std::optional<Outcome> outcome(std::span<const uint8_t>) const override { return std::nullopt; }
};

TEST(Held, AnEndingCompletedOnTheHeavierBranchBringsTheMatchBackOnTheOneEverySeatPlayed) {
  // An ending E of seats 1 and 2 on seat 0's step s. Above s a fork: branch P, on which every seat moved above the step
  // after s (1, 2, 0, 1), and the heavier branch Q of seats 0 and 1 only (1, 0, 1, 0, 1). Seat 0 has ended on Q's third
  // step; seat 1's end move there completes an ending E2 on Q.
  const auto rules = std::make_shared<Choose>();
  const std::vector<PlayerId> people{PlayerId{"zero"}, PlayerId{"one"}, PlayerId{"two"}};
  testing::Counting random{1};
  Match inviter = std::move(*Match::invite(rules, people, people[0], {}, testing::seedOf(people[0]), random));
  const Bytes invitation = inviter.takeOutbox().front();
  Records base;
  for (size_t k = 1; k < 3; ++k) {
    Match m = std::move(*Match::open(invitation, people[0], rules, people[k], testing::seedOf(people[k])));
    ASSERT_TRUE(m.accept());
    for (Bytes& b : m.takeOutbox())
      base.emplace_back(people[k], std::move(b));
  }
  for (const auto& [from, b] : base)
    inviter.receive(from, b);
  for (Bytes& b : inviter.takeOutbox())
    base.emplace_back(people[0], std::move(b));
  const auto device = [&](Seat seat, const Records& records) {
    Match m = std::move(*Match::open(invitation, people[0], rules, people[seat], testing::seedOf(people[seat])));
    for (const auto& [from, b] : records)
      m.receive(from, b);
    return m;
  };
  // Plays `seats` in turn on `records`, each naming the next; the records with the new moves.
  const auto line = [&](Records records, const std::vector<Seat>& seats, Seat after) {
    for (size_t k = 0; k < seats.size(); ++k) {
      Match m = device(seats[k], records);
      const uint8_t next = k + 1 < seats.size() ? seats[k + 1] : after;
      EXPECT_TRUE(m.play(std::span(&next, 1))) << "move " << k;
      records.emplace_back(people[seats[k]], m.takeOutbox().back());
    }
    return records;
  };
  const auto s = line(base, {0}, 1);
  const auto p = line(s, {1, 2, 0, 1}, 2);
  const auto q = line(s, {1, 0, 1, 0, 1}, 0);
  const auto endOn = [&](Seat seat, const Records& records) {
    Match m = device(seat, records);
    EXPECT_TRUE(m.end());
    return std::make_pair(people[seat], m.takeOutbox().back());
  };
  const Records onQ3(q.begin(), q.begin() + static_cast<long>(s.size() + 3));
  Records all = q;
  all.insert(all.end(), p.begin() + static_cast<long>(s.size()), p.end());
  all.push_back(endOn(1, s));
  all.push_back(endOn(2, s));
  all.push_back(endOn(0, onQ3));
  const auto last = endOn(1, onQ3);

  Match m = device(2, all);
  const uint64_t i = s.size() - base.size(); // the index of s (base ends with the start, at index 0)
  ASSERT_TRUE(m.outcome()) << "E stands: Q, the heavier, is the continuation, and seat 2 is not on it";
  EXPECT_EQ(m.length(), i + 2) << "the log stops after Q's first step";
  EXPECT_EQ(MatchProbe::logAt(m, i + 1), moveHashOf(q[s.size()].second));
  m.receive(last.first, last.second);
  EXPECT_FALSE(m.outcome()) << "Q is ended now; P, every seat on it, comes back, and E is void on it";
  EXPECT_EQ(MatchProbe::logAt(m, i + 1), moveHashOf(p[s.size()].second));
  EXPECT_EQ(m.length(), i + 5);
  EXPECT_EQ(MatchProbe::seatsOnLogFrom(m, i + 1), 3u);
  EXPECT_TRUE(MatchProbe::settlesAsFromZero(m));
}

// A commitment as a seat that does not follow the kit makes it (docs/FORMAT.md § Values made from secrets).
Digest commitmentFor(const MatchId& match, uint64_t exchange, Seat seat, const Digest& secret,
                     std::span<const uint8_t> choice) {
  std::array<uint8_t, 8> at{};
  for (int k = 0; k < 8; ++k)
    at[7 - k] = static_cast<uint8_t>(exchange >> (8 * k));
  const uint8_t s = seat;
  return labelledHash(label::kCommit, {std::span<const uint8_t>(match.bytes), at, std::span<const uint8_t>(&s, 1),
                                       std::span<const uint8_t>(secret), choice});
}

// A second commitment of a seat for the step of commitments `commit` is in, and a reveal that opens it naming
// `step`: what a seat that does not follow the kit can send after the others played on. `lower`: a second commitment
// with a lower hash than `commit`, else a higher.
std::pair<Bytes, Bytes> aSecondCommitmentAndItsReveal(const Bytes& commit, const std::vector<MoveHash>& step,
                                                      bool lower) {
  const Move real = std::get<Move>(*decode(commit));
  const uint8_t choice = 9;
  for (uint8_t v = 1;; ++v) {
    Digest secret{};
    secret[0] = v;
    const Digest value = commitmentFor(real.match, real.index, real.seat, secret, std::span(&choice, 1));
    Move second = real;
    second.payload.assign(value.begin(), value.end());
    Bytes bytes = *encode(second);
    if (lower != (moveHashOf(bytes) < moveHashOf(commit)))
      continue;
    Move reveal = real;
    reveal.index = real.index + 1;
    reveal.step = step;
    reveal.previous = stepHashOf(step);
    reveal.action = Action::Reveal;
    reveal.state = StateHash{};
    reveal.payload.assign(secret.begin(), secret.end());
    reveal.payload.push_back(choice);
    return {std::move(bytes), *encode(reveal)};
  }
}

// High card, where a give-up is scored on the points so far.
class HighCardOnPoints final : public Rules {
public:
  std::string_view game() const override { return base_.game(); }
  uint32_t version() const override { return 1; }
  size_t maxStateBytes() const override { return base_.maxStateBytes(); }
  Roe<Bytes> start(size_t n, std::span<const uint8_t> o, const Digest& c) const override {
    return base_.start(n, o, c);
  }
  Turn turn(std::span<const uint8_t> s) const override { return base_.turn(s); }
  Roe<Bytes> play(std::span<const uint8_t> s, Seat seat, std::span<const uint8_t> m) const override {
    return base_.play(s, seat, m);
  }
  std::optional<Outcome> outcome(std::span<const uint8_t> s) const override { return base_.outcome(s); }
  std::optional<Outcome> gaveUp(std::span<const uint8_t> s, Seat, std::span<const HeldMove>) const override {
    if (s[2] == s[3])
      return Outcome{Outcome::Kind::Drawn, {}};
    return Outcome{Outcome::Kind::Won, {static_cast<Seat>(s[2] > s[3] ? 0 : 1)}};
  }

private:
  testing::HighCard base_;
};

TEST(Held, ARevealOpeningASeatsSecondCommitmentDoesNotTakeAwayTheStepItNames) {
  // Two rounds of high card, Bob wins both. Alice then sends a second commitment for round one with a lower hash, and
  // a reveal naming round one's step of commitments that opens it. The step is still found by its hash among the
  // commitments the reveals open (pp-specs PL018), her double is void (every seat played on, PL016), and Bob has won,
  // in every place the two records can take among the others, in the order sent and the reverse.
  testing::Fork f(std::make_shared<HighCardOnPoints>());
  size_t first = 0;
  for (const auto& [a, b] : {std::pair<uint8_t, uint8_t>{3, 7}, {2, 8}}) {
    ASSERT_TRUE(f.a1->commit(std::span(&a, 1)));
    const size_t commit = f.take(*f.a1, kAlice);
    first = first ? first : commit;
    f.giveOne(*f.b1, commit);
    ASSERT_TRUE(f.b1->commit(std::span(&b, 1)));
    f.giveOne(*f.a1, f.take(*f.b1, kBob));
    ASSERT_TRUE(f.a1->reveal());
    ASSERT_TRUE(f.b1->reveal());
    f.giveOne(*f.b1, f.take(*f.a1, kAlice));
    f.giveOne(*f.a1, f.take(*f.b1, kBob));
  }
  f.give(*f.b2, 0);
  ASSERT_EQ(f.b2->outcome(), (Outcome{Outcome::Kind::Won, {1}}));
  const auto [second, reveal] =
      aSecondCommitmentAndItsReveal(f.sent[first].second, MatchProbe::logMovesAt(*f.b2, 1), true);
  std::vector<std::pair<PlayerId, Bytes>> honest;
  for (const auto& [from, b] : f.sent)
    if (!std::holds_alternative<Invitation>(*decode(b)))
      honest.emplace_back(from, b);
  size_t orders = 0;
  for (bool reversed : {false, true}) {
    if (reversed)
      std::reverse(honest.begin(), honest.end());
    for (size_t i = 0; i <= honest.size(); ++i) {
      for (size_t j = 0; j <= honest.size() + 1; ++j) {
        auto records = honest;
        records.insert(records.begin() + static_cast<long>(i), {kAlice, second});
        records.insert(records.begin() + static_cast<long>(j), {kAlice, reveal});
        auto m = Match::open(f.invitation, kAlice, f.rules, kBob, testing::seedOf(kBob));
        ASSERT_TRUE(m);
        for (const auto& [from, b] : records)
          m->receive(from, b);
        EXPECT_EQ(m->outcome(), (Outcome{Outcome::Kind::Won, {1}})) << "order " << orders;
        EXPECT_EQ(m->length(), f.b2->length()) << "order " << orders;
        EXPECT_TRUE(MatchProbe::settlesAsFromZero(*m)) << "order " << orders;
        ++orders;
      }
    }
  }
  EXPECT_GT(orders, 200u);
}

TEST(Held, AStepIsFormedByARevealThatOpensItsSeatsCommitmentInItWhenEverItComes) {
  // A round of high card: Alice and Bob commit, Bob reveals. Alice sends a second commitment, higher than her first,
  // a reveal that opens it listing a step not held, one that opens nothing listing the step of the second commitment
  // and Bob's, one that opens the second commitment listing that step, and a give-up on that step. Only the last
  // reveal forms the step (pp-specs PL018), however the records come, and every order settles alike, as from index 0:
  // in every order of Alice's five records, before Bob's and after.
  testing::Fork f(std::make_shared<HighCardOnPoints>());
  const uint8_t a = 3, b = 7;
  ASSERT_TRUE(f.a1->commit(std::span(&a, 1)));
  const size_t ca = f.take(*f.a1, kAlice);
  f.giveOne(*f.b1, ca);
  ASSERT_TRUE(f.b1->commit(std::span(&b, 1)));
  const size_t cb = f.take(*f.b1, kBob);
  f.giveOne(*f.a1, cb);
  ASSERT_TRUE(f.b1->reveal());
  f.take(*f.b1, kBob);
  std::vector<MoveHash> nowhere(2);
  nowhere[0].bytes[0] = 0x77;
  nowhere[1].bytes[0] = 0x78;
  const auto [second, opens] = aSecondCommitmentAndItsReveal(f.sent[ca].second, nowhere, false);
  const MoveHash other = stepHashOf(std::vector<MoveHash>{moveHashOf(second), moveHashOf(f.sent[cb].second)});
  Move opensIt = std::get<Move>(*decode(opens));
  opensIt.step = {moveHashOf(second), moveHashOf(f.sent[cb].second)};
  opensIt.previous = other;
  Move names = opensIt;
  names.payload[5] ^= 0x55; // opens nothing
  Records alices{{kAlice, second}, {kAlice, opens}, {kAlice, *encode(names)}};
  {
    auto m = Match::open(f.invitation, kAlice, f.rules, kBob, testing::seedOf(kBob));
    f.give(*m, 0);
    for (const auto& [from, x] : alices)
      m->receive(from, x);
    EXPECT_FALSE(MatchProbe::holdsStep(*m, 1, other)) << "no reveal that opens its seat's commitment in it";
    alices.emplace_back(kAlice, *encode(opensIt));
    m->receive(kAlice, alices.back().second);
    const auto state = MatchProbe::stateHashAbove(*m, 1, other);
    ASSERT_TRUE(state) << "the step the reveal names is formed";
    Move giveUp = opensIt;
    giveUp.action = Action::GiveUp;
    giveUp.payload.clear();
    giveUp.step.clear();
    giveUp.state = *state;
    alices.emplace_back(kAlice, *encode(giveUp));
  }
  Records others;
  for (const auto& [from, x] : f.sent)
    if (!std::holds_alternative<Invitation>(*decode(x)))
      others.emplace_back(from, x);
  std::sort(alices.begin(), alices.end());
  std::optional<std::optional<Outcome>> outcome;
  size_t orders = 0;
  do {
    for (const bool before : {false, true}) {
      auto m = Match::open(f.invitation, kAlice, f.rules, kBob, testing::seedOf(kBob));
      ASSERT_TRUE(m);
      for (const auto& [from, x] : before ? alices : others)
        m->receive(from, x);
      for (const auto& [from, x] : before ? others : alices)
        m->receive(from, x);
      EXPECT_TRUE(MatchProbe::holdsStep(*m, 1, other)) << "order " << orders;
      EXPECT_TRUE(MatchProbe::settlesAsFromZero(*m)) << "order " << orders;
      if (!outcome)
        outcome = m->outcome();
      EXPECT_EQ(m->outcome(), *outcome) << "order " << orders;
      ++orders;
    }
  } while (std::next_permutation(alices.begin(), alices.end()));
  EXPECT_EQ(orders, 240u);
}

// Three seats; each sealed round, every seat picks 0 to 9, and the round counts. With `rounds`, seat 2 wins after
// that many; else no end.
class SealedRounds final : public Rules {
public:
  explicit SealedRounds(uint8_t rounds = 0) : rounds_(rounds) {}
  std::string_view game() const override { return "sealed-rounds"; }
  uint32_t version() const override { return 1; }
  size_t maxStateBytes() const override { return 3; }
  // state: rounds, the seats that revealed in this one (a bit each), players
  Roe<Bytes> start(size_t players, std::span<const uint8_t>, const Digest&) const override {
    return Bytes{0, 0, static_cast<uint8_t>(players)};
  }
  Turn turn(std::span<const uint8_t> s) const override {
    Turn t{TurnKind::Sealed, {}};
    for (Seat k = 0; k < s[2]; ++k)
      t.seats.push_back(k);
    return t;
  }
  Roe<Bytes> play(std::span<const uint8_t> s, Seat seat, std::span<const uint8_t> m) const override {
    if (seat >= s[2] || m.size() != 1 || m[0] > 9 || (s[1] >> seat & 1))
      return Error("not allowed");
    Bytes next(s.begin(), s.end());
    next[1] = static_cast<uint8_t>(next[1] | 1 << seat);
    if (next[1] == (1 << s[2]) - 1) {
      ++next[0];
      next[1] = 0;
    }
    return next;
  }
  std::optional<Outcome> outcome(std::span<const uint8_t> s) const override {
    if (rounds_ == 0 || s[0] < rounds_)
      return std::nullopt;
    return Outcome{Outcome::Kind::Won, {2}};
  }

private:
  uint8_t rounds_;
};

// Three seats, three devices, two sealed rounds played (one where the first ends the match); `commits[k]` and the log's
// steps of commitments of round one.
struct ThreeSealed {
  std::shared_ptr<const Rules> rules = std::make_shared<SealedRounds>();
  std::vector<PlayerId> people{PlayerId{"zero"}, PlayerId{"one"}, PlayerId{"two"}};
  Bytes invitation;
  Records sent;
  std::vector<std::optional<Match>> devices;
  std::vector<Bytes> commits; // round one's, by seat

  void post(size_t k) {
    for (Bytes& b : devices[k]->takeOutbox()) {
      for (auto& d : devices)
        d->receive(people[k], b);
      sent.emplace_back(people[k], std::move(b));
    }
  }
  Match fresh() const {
    auto m = Match::open(invitation, people[0], rules, people[2], testing::seedOf(people[2]));
    for (const auto& [from, b] : sent)
      m->receive(from, b);
    return std::move(*m);
  }
};

ThreeSealed twoSealedRounds(uint8_t endAfter = 0) {
  ThreeSealed t;
  t.rules = std::make_shared<SealedRounds>(endAfter);
  testing::Counting random{1};
  t.devices.emplace_back(
      std::move(*Match::invite(t.rules, t.people, t.people[0], {}, testing::seedOf(t.people[0]), random)));
  t.invitation = t.devices[0]->takeOutbox().front();
  for (size_t k = 1; k < 3; ++k)
    t.devices.emplace_back(
        std::move(*Match::open(t.invitation, t.people[0], t.rules, t.people[k], testing::seedOf(t.people[k]))));
  for (size_t k = 1; k < 3; ++k) {
    EXPECT_TRUE(t.devices[k]->accept());
    t.post(k);
  }
  t.post(0); // the start
  for (uint8_t round = 0; round < (endAfter == 1 ? 1 : 2); ++round) {
    for (size_t k = 0; k < 3; ++k) {
      const uint8_t choice = static_cast<uint8_t>(k + round);
      EXPECT_TRUE(t.devices[k]->commit(std::span(&choice, 1)));
      t.post(k);
      if (round == 0)
        t.commits.push_back(t.sent.back().second);
    }
    for (size_t k = 0; k < 3; ++k) {
      EXPECT_TRUE(t.devices[k]->reveal());
      t.post(k);
    }
  }
  return t;
}

TEST(Held, OneSeatsRevealsOpeningTwoOfItsCommitmentsLeaveTheMatchGoingOn) {
  // Seat 0 sends a second commitment for round one, lower than its first, and a reveal naming round one's step that
  // opens it, after every seat played round two: the step is found (one seat with two opened), and the double is void.
  const ThreeSealed t = twoSealedRounds();
  Match m = t.fresh();
  ASSERT_EQ(m.length(), 5u);
  const MoveHash roundOne = MatchProbe::logAt(m, 1);
  const auto [second, reveal] = aSecondCommitmentAndItsReveal(t.commits[0], MatchProbe::logMovesAt(m, 1), true);
  m.receive(t.people[0], second);
  m.receive(t.people[0], reveal);
  EXPECT_FALSE(m.outcome());
  EXPECT_EQ(m.length(), 5u);
  EXPECT_EQ(MatchProbe::logAt(m, 1), roundOne);
  EXPECT_TRUE(MatchProbe::settlesAsFromZero(m));
}

TEST(Held, TwoSeatsDoublingAfterEverySeatPlayedOnTakeNothingFromTheThird) {
  // Seats 0 and 1 each send a second commitment for round one, lower than their first, and a reveal naming round
  // one's step that opens it. Round one's step is formed from the moves the others' reveals list, so it stays, with
  // round two on it; every seat played on above it, so both doubles are void (pp-specs PL016, PL018, PL019) and the
  // match is as it was, won by seat 2 where it was won: after round two, or after round one, whose outcome is kept. In
  // every order of the four records, after the others and before them.
  for (const uint8_t endAfter : {uint8_t{0}, uint8_t{1}, uint8_t{2}}) {
    const ThreeSealed t = twoSealedRounds(endAfter);
    ASSERT_EQ(t.fresh().outcome(), endAfter ? std::optional(Outcome{Outcome::Kind::Won, {2}}) : std::nullopt);
    const Match played = t.fresh();
    const std::vector<MoveHash> roundOne = MatchProbe::logMovesAt(played, 1);
    Records forged;
    for (size_t k = 0; k < 2; ++k) {
      const auto [second, reveal] = aSecondCommitmentAndItsReveal(t.commits[k], roundOne, true);
      forged.emplace_back(t.people[k], second);
      forged.emplace_back(t.people[k], reveal);
    }
    std::sort(forged.begin(), forged.end());
    size_t orders = 0;
    do {
      for (bool before : {false, true}) {
        auto m = Match::open(t.invitation, t.people[0], t.rules, t.people[2], testing::seedOf(t.people[2]));
        ASSERT_TRUE(m);
        if (before)
          for (const auto& [from, b] : forged)
            m->receive(from, b);
        for (const auto& [from, b] : t.sent)
          m->receive(from, b);
        if (!before)
          for (const auto& [from, b] : forged)
            m->receive(from, b);
        EXPECT_EQ(m->outcome(), played.outcome()) << "order " << orders;
        EXPECT_EQ(m->length(), played.length()) << "order " << orders;
        EXPECT_EQ(MatchProbe::logAt(*m, 1), MatchProbe::logAt(played, 1)) << "order " << orders;
        EXPECT_TRUE(MatchProbe::settlesAsFromZero(*m)) << "order " << orders;
      }
      ++orders;
    } while (std::next_permutation(forged.begin(), forged.end()));
    EXPECT_EQ(orders, 24u);
  }
}

TEST(Held, ARevealListingMovesThatAreNotOneStepOfTheTurnFormsNothing) {
  // Seat 0 sends a second commitment for round one and reveals opening it, listing moves that hash to the reveal's
  // `previous` but are not a step of round one: out of seat order, a seat twice, a seat missing, a move of another
  // index, a move that is not a commitment, a commitment after another step. None forms a step, and the match is as it
  // was; the same reveal listing its commitment and the others' forms that step (pp-specs PL019).
  const ThreeSealed t = twoSealedRounds();
  const Match played = t.fresh();
  const std::vector<MoveHash> one = MatchProbe::logMovesAt(played, 1);
  const auto [second, ignored] = aSecondCommitmentAndItsReveal(t.commits[0], one, true);
  const MoveHash mine = moveHashOf(second);
  Move notACommit = std::get<Move>(*decode(t.commits[2]));
  notACommit.action = Action::Play;
  notACommit.payload = {1};
  const Bytes notACommitBytes = *encode(notACommit);
  Move elsewhere = std::get<Move>(*decode(t.commits[2]));
  elsewhere.previous.bytes[0] ^= 1;
  const Bytes elsewhereBytes = *encode(elsewhere);
  const std::vector<std::vector<MoveHash>> lists{
      {one[1], mine, one[2]},                               // out of seat order
      {mine, one[0], one[2]},                               // seat 0 twice
      {mine, one[1]},                                       // seat 2 missing
      {mine, one[1], one[2], one[0]},                       // a seat outside the turn
      {mine, one[1], MatchProbe::logMovesAt(played, 3)[2]}, // a move of another index
      {mine, one[1], moveHashOf(notACommitBytes)},          // not a commitment
      {mine, one[1], moveHashOf(elsewhereBytes)},           // after another step
  };
  for (size_t k = 0; k <= lists.size(); ++k) {
    const std::vector<MoveHash> list = k < lists.size() ? lists[k] : std::vector<MoveHash>{mine, one[1], one[2]};
    const auto [again, reveal] = aSecondCommitmentAndItsReveal(t.commits[0], list, true);
    ASSERT_EQ(again, second);
    Match m = t.fresh();
    m.receive(t.people[2], notACommitBytes);
    m.receive(t.people[2], elsewhereBytes);
    m.receive(t.people[0], second);
    m.receive(t.people[0], reveal);
    EXPECT_EQ(MatchProbe::holdsStep(m, 1, stepHashOf(list)), k == lists.size()) << "list " << k;
    EXPECT_EQ(m.outcome(), played.outcome()) << "list " << k;
    EXPECT_EQ(m.length(), played.length()) << "list " << k;
    EXPECT_EQ(MatchProbe::logAt(m, 1), MatchProbe::logAt(played, 1)) << "list " << k;
    EXPECT_TRUE(MatchProbe::settlesAsFromZero(m)) << "list " << k;
  }
}

TEST(Held, ABarredDeviceForgetsTheStepOnlyItsOwnUnsentRevealNamed) {
  // Bob's device reveals, but the carrier never takes the reveal; Alice sends a second, lower commitment. The step of
  // the first two commitments stands on that device only because its own reveal names it. Barred, the device drops
  // its outbox, and with it that step: it holds what a device given the same records forms (pp-specs PL019).
  testing::Fork f(std::make_shared<HighCardOnPoints>());
  const uint8_t a = 3, b = 7;
  ASSERT_TRUE(f.a1->commit(std::span(&a, 1)));
  const size_t ca = f.take(*f.a1, testing::kAlice);
  ASSERT_TRUE(f.b1->commit(std::span(&b, 1)));
  const size_t cb = f.take(*f.b1, testing::kBob);
  f.giveOne(*f.b1, ca);
  ASSERT_TRUE(f.b1->reveal());
  const MoveHash named =
      stepHashOf(std::vector<MoveHash>{moveHashOf(f.sent[ca].second), moveHashOf(f.sent[cb].second)});
  const Bytes second = aSecondCommitmentAndItsReveal(f.sent[ca].second, {named}, true).first;
  f.b1->receive(testing::kAlice, second);
  ASSERT_TRUE(MatchProbe::holdsStep(*f.b1, 1, named)) << "named by its own reveal";
  f.b1->bar();
  EXPECT_FALSE(MatchProbe::holdsStep(*f.b1, 1, named)) << "no reveal held names it now";
  EXPECT_TRUE(MatchProbe::settlesAsFromZero(*f.b1));
}

} // namespace
} // namespace pp::play
