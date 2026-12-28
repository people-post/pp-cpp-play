// The work a device can be made to do by the records it holds (pp-specs PL018): at eight seats, seven people send as
// many moves as the carrier carries for each, every one a fork, and the device holds them all. It keeps a step for
// each, and each record costs it a few steps of the rules, not a settling of all it holds.

#include "play/Hash.h"
#include "play/Match.h"
#include "play/Record.h"
#include "fork.h"
#include "games.h"
#include "people.h"
#include "probe.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace pp::play {
namespace {

// Seats in a ring, seat 0 first; each in turn plays any two bytes, which only count. No end.
class Wide final : public Rules {
public:
  std::string_view game() const override { return "wide"; }
  uint32_t version() const override { return 1; }
  size_t maxStateBytes() const override { return 4; }
  Roe<Bytes> start(size_t players, std::span<const uint8_t>, const Digest&) const override {
    return Bytes{0, 0, 0, static_cast<uint8_t>(players)};
  }
  Turn turn(std::span<const uint8_t> s) const override { return Turn{TurnKind::Open, {s[2]}}; }
  Roe<Bytes> play(std::span<const uint8_t> s, Seat seat, std::span<const uint8_t> move) const override {
    if (seat != s[2] || move.size() != 2)
      return Error("not allowed");
    const unsigned n = (unsigned{s[0]} << 8 | s[1]) + 1;
    return Bytes{static_cast<uint8_t>(n >> 8), static_cast<uint8_t>(n), static_cast<uint8_t>((seat + 1) % s[3]), s[3]};
  }
  std::optional<Outcome> outcome(std::span<const uint8_t>) const override { return std::nullopt; }
};

StateHash stateHashOf(uint64_t index, std::span<const uint8_t> state) {
  std::array<uint8_t, 8> i{};
  for (int k = 0; k < 8; ++k)
    i[7 - k] = static_cast<uint8_t>(index >> (8 * k));
  return StateHash{labelledHash(label::kState, {i, state})};
}

TEST(Flood, SevenOfEightSeatsSendAllTheyMayAsForksAndADeviceHoldsThemAtACostPerRecord) {
  // Seats 0 to 6 send n moves each: seat 0 forks n ways at index 1, and each later seat answers one fork of the seat
  // before, so the device holds n chains of seven steps under index 1. Seat 7's device is never reached by its turn.
  // n is what the carrier carries for a person, less the acceptance and the start.
  constexpr size_t n = limit::kPerPerson - 2;
  const auto rules = std::make_shared<Wide>();
  std::vector<PlayerId> people;
  for (int k = 0; k < 8; ++k)
    people.push_back(PlayerId{"seat" + std::to_string(k)});
  testing::Counting random{1};
  Match inviter = std::move(*Match::invite(rules, people, people[0], {}, testing::seedOf(people[0]), random));
  const Bytes invitation = inviter.takeOutbox().front();
  std::vector<std::pair<PlayerId, Bytes>> sent;
  for (size_t k = 1; k < 8; ++k) {
    Match m = std::move(*Match::open(invitation, people[0], rules, people[k], testing::seedOf(people[k])));
    ASSERT_TRUE(m.accept());
    for (Bytes& b : m.takeOutbox())
      sent.emplace_back(people[k], std::move(b));
  }
  for (const auto& [from, b] : sent)
    inviter.receive(from, b);
  for (Bytes& b : inviter.takeOutbox())
    sent.emplace_back(people[0], std::move(b));
  const auto aDevice = [&] {
    Match m = std::move(*Match::open(invitation, people[0], rules, people[7], testing::seedOf(people[7])));
    for (const auto& [from, b] : sent)
      m.receive(from, b);
    return m;
  };
  const Match device = aDevice();
  ASSERT_EQ(device.length(), 1u);

  struct Tip {
    MoveHash hash;
    Bytes state;
  };
  std::vector<Tip> tips(n, Tip{MatchProbe::logAt(device, 0), Bytes{0, 0, 0, 8}});
  std::vector<std::pair<PlayerId, Bytes>> flood;
  for (Seat seat = 0; seat < 7; ++seat) {
    for (size_t k = 0; k < n; ++k) {
      Tip& tip = tips[k];
      const uint64_t index = seat + 1;
      const Move m{device.id(),
                   index,
                   tip.hash,
                   seat,
                   stateHashOf(index, tip.state),
                   Action::Play,
                   Bytes{static_cast<uint8_t>(k >> 8), static_cast<uint8_t>(k)}};
      const Bytes b = *encode(m);
      flood.emplace_back(people[seat], b);
      tip = Tip{moveHashOf(b), *rules->play(tip.state, seat, m.payload)};
    }
  }
  // Each device is given the flood in one order: as made, then each chain's moves from the top down, so that a move
  // is held before the step it rests on and seat 0's move brings a chain of seven in at once.
  std::vector<std::pair<PlayerId, Bytes>> topDown(flood.rbegin(), flood.rend());
  std::optional<MoveHash> top;
  for (const auto* order : {&flood, &topDown}) {
    Match m = aDevice();
    const uint64_t applied = MatchProbe::stepsApplied(m);
    const size_t steps = MatchProbe::steps(m);
    uint64_t most = 0;
    for (const auto& [from, b] : *order) {
      const uint64_t before = MatchProbe::stepsApplied(m);
      ASSERT_NE(m.receive(from, b), Receipt::Refused);
      most = std::max(most, MatchProbe::stepsApplied(m) - before);
    }
    const uint64_t all = MatchProbe::stepsApplied(m) - applied;
    std::fprintf(stderr, "%zu records: %zu steps kept, %llu steps applied, at most %llu for one record\n",
                 order->size(), MatchProbe::steps(m) - steps, static_cast<unsigned long long>(all),
                 static_cast<unsigned long long>(most));
    EXPECT_EQ(m.length(), 8u);
    EXPECT_EQ(MatchProbe::steps(m) - steps, order->size()) << "one step kept for each move";
    EXPECT_LE(most, 8u) << "a record costs at most the steps it brings in";
    EXPECT_LE(all, 2 * order->size());
    if (!top)
      top = MatchProbe::logAt(m, 7);
    EXPECT_EQ(MatchProbe::logAt(m, 7), *top) << "the same log in either order";
    EXPECT_TRUE(MatchProbe::settlesAsFromZero(m));
  }
}

// Seats in a sealed round, every round: each picks 0 to 9. No end.
class SealedWide final : public Rules {
public:
  std::string_view game() const override { return "sealed-wide"; }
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
  std::optional<Outcome> outcome(std::span<const uint8_t>) const override { return std::nullopt; }
};

Digest commitmentFor(const MatchId& match, uint64_t exchange, Seat seat, const Digest& secret, uint8_t choice) {
  std::array<uint8_t, 8> at{};
  for (int k = 0; k < 8; ++k)
    at[7 - k] = static_cast<uint8_t>(exchange >> (8 * k));
  const uint8_t s = seat;
  return labelledHash(label::kCommit, {std::span<const uint8_t>(match.bytes), at, std::span<const uint8_t>(&s, 1),
                                       std::span<const uint8_t>(secret), std::span(&choice, 1)});
}

TEST(Flood, SealedRoundsCostAStepHashedPerRecordInAnyOrder) {
  // Eight seats in a sealed round. `flooding` seats each send as many commitments as they may, with a reveal opening
  // each; the rest one commitment and its reveal. Each reveal lists its own commitment and the first of each other
  // seat, so every reveal lists seat 7's one commitment. A device hashes a step of several for each reveal, the step it
  // names, and for each commitment that becomes its seat's lowest once every seat has one: at most one per record,
  // in any order. Given reveals first, commitments first, everything but seat 7's commitment and then that (each
  // reveal's step formed once when it comes), or each seat's first commitment and then the rest by falling hash (each
  // a new lowest), before the reveals or after them (pp-specs PL018, PL019).
  const auto rules = std::make_shared<SealedWide>();
  std::vector<PlayerId> people;
  for (int k = 0; k < 8; ++k)
    people.push_back(PlayerId{"seat" + std::to_string(k)});
  testing::Counting random{1};
  Match inviter = std::move(*Match::invite(rules, people, people[0], {}, testing::seedOf(people[0]), random));
  const Bytes invitation = inviter.takeOutbox().front();
  std::vector<std::pair<PlayerId, Bytes>> sent;
  for (size_t k = 1; k < 8; ++k) {
    Match m = std::move(*Match::open(invitation, people[0], rules, people[k], testing::seedOf(people[k])));
    ASSERT_TRUE(m.accept());
    for (Bytes& b : m.takeOutbox())
      sent.emplace_back(people[k], std::move(b));
  }
  for (const auto& [from, b] : sent)
    inviter.receive(from, b);
  for (Bytes& b : inviter.takeOutbox())
    sent.emplace_back(people[0], std::move(b));
  const auto aDevice = [&] {
    Match m = std::move(*Match::open(invitation, people[0], rules, people[7], testing::seedOf(people[7])));
    for (const auto& [from, b] : sent)
      m.receive(from, b);
    return m;
  };
  const Match device = aDevice();
  ASSERT_EQ(device.length(), 1u);
  const MoveHash start = MatchProbe::logAt(device, 0);
  const Bytes state{0, 0, 8};
  constexpr size_t n = limit::kPerPerson / 2 - 1;
  for (const size_t flooding : {size_t{1}, size_t{2}, size_t{7}}) {
    // Each seat's commitments, its first with the choice its seat number, and the step of the first of each.
    std::vector<std::vector<std::pair<Bytes, Bytes>>> made(8); // per seat: commitment, its reveal's payload
    for (Seat seat = 0; seat < 8; ++seat) {
      for (size_t j = 0; j < (seat < flooding ? n : 1); ++j) {
        Digest secret{};
        secret[0] = seat;
        secret[1] = static_cast<uint8_t>(j >> 8);
        secret[2] = static_cast<uint8_t>(j);
        const uint8_t choice = seat;
        const Digest value = commitmentFor(device.id(), 1, seat, secret, choice);
        const Move commit{
            device.id(), 1, start, seat, stateHashOf(1, state), Action::Commit, Bytes(value.begin(), value.end())};
        Bytes payload(secret.begin(), secret.end());
        payload.push_back(choice);
        made[seat].emplace_back(*encode(commit), std::move(payload));
      }
    }
    std::vector<MoveHash> firsts;
    for (Seat seat = 0; seat < 8; ++seat)
      firsts.push_back(moveHashOf(made[seat].front().first));
    const MoveHash step = stepHashOf(firsts);
    std::vector<std::pair<PlayerId, Bytes>> commits, reveals;
    for (Seat seat = 0; seat < 8; ++seat) {
      for (size_t j = 0; j < made[seat].size(); ++j) {
        commits.emplace_back(people[seat], made[seat][j].first);
        // The step of this commitment and the others' first: the step the others revealed on, for the first.
        std::vector<MoveHash> names = firsts;
        names[seat] = moveHashOf(made[seat][j].first);
        Move reveal{device.id(),         2, stepHashOf(names), seat, stateHashOf(2, state), Action::Reveal,
                    made[seat][j].second};
        reveal.step = std::move(names);
        reveals.emplace_back(people[seat], *encode(reveal));
      }
    }
    std::vector<std::pair<PlayerId, Bytes>> listedLast = commits;
    std::erase_if(listedLast, [&](const auto& r) { return r.second == made[7].front().first; });
    listedLast.insert(listedLast.end(), reveals.begin(), reveals.end());
    listedLast.emplace_back(people[7], made[7].front().first);
    std::vector<std::pair<PlayerId, Bytes>> falling, rest;
    for (Seat seat = 0; seat < 8; ++seat)
      for (size_t j = 0; j < made[seat].size(); ++j)
        (j == 0 ? falling : rest).emplace_back(people[seat], made[seat][j].first);
    std::sort(rest.begin(), rest.end(),
              [](const auto& x, const auto& y) { return moveHashOf(y.second) < moveHashOf(x.second); });
    falling.insert(falling.end(), rest.begin(), rest.end());
    std::vector<std::pair<PlayerId, Bytes>> fallingAfter = reveals;
    fallingAfter.insert(fallingAfter.end(), falling.begin(), falling.end());
    falling.insert(falling.end(), reveals.begin(), reveals.end());
    const std::array<std::pair<const char*, std::vector<std::pair<PlayerId, Bytes>>>, 5> orders{{
        {"reveals first",
         [&] {
           auto o = reveals;
           o.insert(o.end(), commits.begin(), commits.end());
           return o;
         }()},
        {"commitments first",
         [&] {
           auto o = commits;
           o.insert(o.end(), reveals.begin(), reveals.end());
           return o;
         }()},
        {"the listed commitment last", listedLast},
        {"falling hashes, reveals last", falling},
        {"reveals, then falling hashes", fallingAfter},
    }};
    for (const auto& [name, order] : orders) {
      Match m = aDevice();
      const uint64_t tried = MatchProbe::stepsTried(m);
      for (const auto& [from, b] : order)
        ASSERT_NE(m.receive(from, b), Receipt::Refused);
      const uint64_t all = MatchProbe::stepsTried(m) - tried;
      const size_t records = commits.size() + reveals.size();
      std::fprintf(stderr, "%zu seats flooding, %s: %zu records, %llu steps of several tried\n", flooding, name,
                   records, static_cast<unsigned long long>(all));
      EXPECT_LE(all, records) << "a step hashed per record at most";
      if (flooding == 1) {
        EXPECT_EQ(MatchProbe::logAt(m, 1), step) << "the step the others revealed on is found";
        EXPECT_EQ(m.length(), 3u);
      }
      EXPECT_TRUE(MatchProbe::settlesAsFromZero(m));
    }
  }
}

// High card, counting the moves it is asked about.
class CountedHighCard final : public Rules {
public:
  std::string_view game() const override { return base_.game(); }
  uint32_t version() const override { return 1; }
  size_t maxStateBytes() const override { return base_.maxStateBytes(); }
  Roe<Bytes> start(size_t n, std::span<const uint8_t> o, const Digest& c) const override {
    return base_.start(n, o, c);
  }
  Turn turn(std::span<const uint8_t> s) const override { return base_.turn(s); }
  Roe<Bytes> play(std::span<const uint8_t> s, Seat seat, std::span<const uint8_t> m) const override {
    ++plays;
    return base_.play(s, seat, m);
  }
  std::optional<Outcome> outcome(std::span<const uint8_t> s) const override { return base_.outcome(s); }
  mutable uint64_t plays = 0;

private:
  testing::HighCard base_;
};

TEST(Flood, AtADoubleTheOtherSeatsRevealsCostAStepOfTheRulesEach) {
  // Alice doubles in a round of high card, and Bob sends as many copies of his reveal as he may, each with another
  // state hash, so none fits. Where the double stands, the kit hands the rules the others' reveals that fit: it asks
  // about one of each seat's, not each copy at each record.
  constexpr size_t n = limit::kPerPerson - 8;
  auto rules = std::make_shared<CountedHighCard>();
  testing::Fork f(rules);
  const uint8_t a = 3, b = 7;
  ASSERT_TRUE(f.a1->commit(std::span(&a, 1)));
  const size_t ca = f.take(*f.a1, testing::kAlice);
  f.giveOne(*f.b1, ca);
  ASSERT_TRUE(f.b1->commit(std::span(&b, 1)));
  f.giveOne(*f.a1, f.take(*f.b1, testing::kBob));
  ASSERT_TRUE(f.b1->reveal());
  const size_t rb = f.take(*f.b1, testing::kBob);
  Match& m = *f.a2;
  f.give(m, 0);
  Move second = std::get<Move>(*decode(f.sent[ca].second));
  second.payload.assign(32, 4);
  m.receive(testing::kAlice, *encode(second));
  const std::optional<Outcome> doubled = m.outcome();
  ASSERT_EQ(doubled, (Outcome{Outcome::Kind::GaveUp, {0}}));
  const Move reveal = std::get<Move>(*decode(f.sent[rb].second));
  const uint64_t before = rules->plays;
  for (size_t k = 0; k < n; ++k) {
    Move copy = reveal;
    copy.state.bytes[0] = static_cast<uint8_t>(k >> 8);
    copy.state.bytes[1] = static_cast<uint8_t>(k);
    copy.state.bytes[2] = 0xaa;
    m.receive(testing::kBob, *encode(copy));
  }
  const uint64_t plays = rules->plays - before;
  std::fprintf(stderr, "%zu reveals that do not fit at a double: %llu moves asked of the rules\n", n,
               static_cast<unsigned long long>(plays));
  EXPECT_LE(plays, 4 * n);
  EXPECT_EQ(m.outcome(), doubled);
  EXPECT_TRUE(MatchProbe::settlesAsFromZero(m));
}

} // namespace
} // namespace pp::play
