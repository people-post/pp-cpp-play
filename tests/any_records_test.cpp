// Records of three seats made at random on any step a device holds: commitments, reveals that open any of a seat's
// commitments or none, reveals listing any moves (out of seat order, a seat twice or missing, moves of another index or
// that are not commitments), wrong state hashes, give-ups and end moves on any branch. Every order of the same records
// must settle alike, and as from index 0 (pp-specs PL018). PP_PLAY_ANY_CASES in the environment runs more cases.

#include "play/Hash.h"
#include "play/Match.h"
#include "play/Record.h"
#include "people.h"
#include "probe.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <vector>

namespace pp::play {
namespace {

// Three sealed rounds of three seats, each picking 0 to 9; seat 2 wins after the third. A give-up is scored naming the
// seats whose reveals were handed and the one that gave up, a draw when an odd number were handed.
class ThreeRounds final : public Rules {
public:
  std::string_view game() const override { return "three-rounds"; }
  uint32_t version() const override { return 1; }
  size_t maxStateBytes() const override { return 3; }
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
    return s[0] >= 3 ? std::optional(Outcome{Outcome::Kind::Won, {2}}) : std::nullopt;
  }
  std::optional<Outcome> gaveUp(std::span<const uint8_t>, Seat seat, std::span<const HeldMove> open) const override {
    std::vector<Seat> seats;
    for (const HeldMove& h : open)
      seats.push_back(h.seat);
    seats.push_back(seat);
    return Outcome{open.size() % 2 ? Outcome::Kind::Drawn : Outcome::Kind::Won, seats};
  }
};

Digest commitmentFor(const MatchId& match, uint64_t exchange, Seat seat, const Digest& secret, uint8_t choice) {
  std::array<uint8_t, 8> at{};
  for (int k = 0; k < 8; ++k)
    at[7 - k] = static_cast<uint8_t>(exchange >> (8 * k));
  const uint8_t s = seat;
  return labelledHash(label::kCommit, {std::span<const uint8_t>(match.bytes), at, std::span<const uint8_t>(&s, 1),
                                       std::span<const uint8_t>(secret), std::span(&choice, 1)});
}

struct Seen {
  uint64_t length = 0;
  size_t settled = 0;
  std::optional<Outcome> outcome;
  Bytes state;
  MoveHash top;
  bool outOfStep = false;
  bool operator==(const Seen&) const = default;
};

Seen seen(const Match& m) {
  const size_t settled = MatchProbe::settled(m);
  return {m.length(),         settled, m.outcome(), m.state(), settled ? MatchProbe::logAt(m, settled - 1) : MoveHash{},
          bool(m.outOfStep())};
}

TEST(AnyRecords, OfThreeSeatsInAnyOrderSettleAlike) {
  const char* more = std::getenv("PP_PLAY_ANY_CASES");
  const int cases = more ? std::atoi(more) : 300;
  const PlayerId alice{"alice"}, bob{"bob"}, carol{"carol"};
  const std::vector<PlayerId> people{alice, bob, carol};
  auto rules = std::make_shared<ThreeRounds>();
  testing::Counting random{1};
  Match inviter = std::move(*Match::invite(rules, people, alice, {}, testing::seedOf(alice), random));
  const Bytes invitation = inviter.takeOutbox().front();
  std::vector<std::pair<PlayerId, Bytes>> base;
  for (const PlayerId& p : {bob, carol}) {
    Match m = std::move(*Match::open(invitation, alice, rules, p, testing::seedOf(p)));
    ASSERT_TRUE(m.accept());
    for (Bytes& b : m.takeOutbox())
      base.emplace_back(p, std::move(b));
  }
  for (const auto& [p, b] : base)
    inviter.receive(p, b);
  for (Bytes& b : inviter.takeOutbox())
    base.emplace_back(alice, std::move(b)); // the start
  const auto fresh = [&] { return std::move(*Match::open(invitation, alice, rules, carol, testing::seedOf(carol))); };
  const MatchId id = inviter.id();
  int differ = 0;
  size_t named = 0, ended = 0;
  for (int c = 0; c < cases; ++c) {
    std::mt19937 rnd(static_cast<unsigned>(c) * 1000003u + 1);
    const auto r = [&](int n) { return static_cast<int>(rnd() % static_cast<unsigned>(n)); };
    Match maker = fresh();
    for (const auto& [p, b] : base)
      maker.receive(p, b);
    std::vector<std::pair<PlayerId, Bytes>> made;
    std::map<uint64_t, std::map<Seat, std::vector<MoveHash>>> commits; // by index and seat
    std::vector<std::pair<uint64_t, MoveHash>> notCommits;
    const int doubles = r(4);
    const auto secretOf = [](Seat s, uint64_t exchange, int j) {
      Digest d{};
      d[0] = static_cast<uint8_t>(1 + s);
      d[1] = static_cast<uint8_t>(exchange);
      d[2] = static_cast<uint8_t>(j);
      return d;
    };
    const auto send = [&](const Move& m) {
      auto bytes = encode(m);
      ASSERT_TRUE(bytes);
      const MoveHash h = moveHashOf(*bytes);
      if (m.action == Action::Commit)
        commits[m.index][m.seat].push_back(h);
      else
        notCommits.emplace_back(m.index, h);
      made.emplace_back(people[m.seat], *bytes);
      maker.receive(people[m.seat], *bytes);
    };
    const int records = 8 + r(26);
    for (int k = 0; k < records; ++k) {
      // A step held: the log's last more often than not.
      std::optional<MatchProbe::Step> on = r(3) ? MatchProbe::lastOnLog(maker) : std::nullopt;
      if (!on) {
        const auto held = MatchProbe::heldSteps(maker);
        if (held.empty())
          continue;
        on = held[static_cast<size_t>(r(static_cast<int>(held.size())))];
      }
      Move m;
      m.match = id;
      m.index = on->index + 1;
      m.previous = on->hash;
      m.state = on->above;
      const uint8_t choice = 0;
      const int what = r(20);
      if (what < 12 && !on->ended) {
        // Each seat commits, or reveals what one of its commitments opens, listing the step.
        for (Seat s = 0; s < 3; ++s) {
          if (!r(12))
            continue;
          m.seat = s;
          if (!on->exchange) {
            const Digest d = commitmentFor(id, m.index, s, secretOf(s, m.index, r(6) < doubles ? r(3) : 0), choice);
            m.action = Action::Commit;
            m.payload.assign(d.begin(), d.end());
          } else {
            int j = 0;
            for (int t = 0; t < 3; ++t)
              if (commitmentFor(id, *on->exchange, s, secretOf(s, *on->exchange, t), choice) == on->commitments[s])
                j = t;
            if (!r(8))
              j = r(3);
            const Digest d = secretOf(s, *on->exchange, j);
            m.action = Action::Reveal;
            m.payload.assign(d.begin(), d.end());
            m.payload.push_back(choice);
            m.step = on->moves;
          }
          Move x = m;
          if (!r(15))
            x.state.bytes[0] ^= 1;
          send(x);
        }
      } else if (what < 17) {
        // A reveal listing moves held at an index of commitments, in any shape the format lets through.
        if (commits.empty())
          continue;
        auto at = commits.begin();
        std::advance(at, r(static_cast<int>(commits.size())));
        std::vector<MoveHash> list;
        for (const auto& [s, hashes] : at->second)
          list.push_back(hashes[static_cast<size_t>(r(static_cast<int>(hashes.size())))]);
        switch (r(8)) {
          case 0:
            if (list.size() > 1)
              std::swap(list[0], list[1]); // out of seat order
            break;
          case 1:
            if (list.size() > 1)
              list[1] = list[0]; // one seat twice
            break;
          case 2:
            if (list.size() > 1)
              list.pop_back(); // a seat missing
            break;
          case 3:
            if (!notCommits.empty()) // a move that is not a commitment, or of another index
              list[0] = notCommits[static_cast<size_t>(r(static_cast<int>(notCommits.size())))].second;
            break;
          case 4:
            if (commits.size() > 1) {
              auto other = commits.begin();
              std::advance(other, r(static_cast<int>(commits.size())));
              list.back() = other->second.begin()->second.front();
            }
            break;
          default:
            break; // one of each seat that committed there
        }
        m.index = at->first + 1;
        m.seat = static_cast<Seat>(r(3));
        m.step = list;
        m.previous = stepHashOf(list);
        m.action = Action::Reveal;
        const Digest d = secretOf(m.seat, at->first, r(4));
        m.payload.assign(d.begin(), d.end());
        m.payload.push_back(choice);
        for (const MatchProbe::Step& s : MatchProbe::heldSteps(maker))
          if (s.index == at->first && s.hash == m.previous)
            m.state = s.above;
        send(m);
      } else {
        m.seat = static_cast<Seat>(r(3));
        m.action = r(2) ? Action::GiveUp : Action::End;
        send(m);
      }
    }
    for (const MatchProbe::Step& s : MatchProbe::heldSteps(maker))
      named += s.moves.size() > 1 ? 1 : 0;
    ended += maker.outcome() ? 1 : 0;
    std::vector<std::pair<PlayerId, Bytes>> all = base;
    all.insert(all.end(), made.begin(), made.end());
    const Seen first = seen(maker);
    bool wrong = false;
    for (int o = 0; o < 10; ++o) {
      auto order = all;
      if (o == 1)
        std::reverse(order.begin(), order.end()); // reveals before what they list, and that before its step
      else if (o > 1)
        std::shuffle(order.begin(), order.end(), rnd);
      Match d = fresh();
      for (const auto& [p, b] : order)
        d.receive(p, b);
      wrong = wrong || !(seen(d) == first) || !MatchProbe::settlesAsFromZero(d);
    }
    if (wrong && ++differ <= 5)
      ADD_FAILURE() << "case " << c << " settles differently in another order";
  }
  EXPECT_EQ(differ, 0);
  EXPECT_GT(named, static_cast<size_t>(cases)) << "steps of several made";
  EXPECT_GT(ended, static_cast<size_t>(cases) / 10) << "matches with an outcome";
}

} // namespace
} // namespace pp::play
