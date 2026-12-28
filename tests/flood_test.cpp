// The work a device can be made to do by the records it holds (pp-specs PL018): at eight seats, seven people send as
// many moves as the carrier carries for each, every one a fork, and the device holds them all. It keeps a step for
// each, and each record costs it a few steps of the rules, not a settling of all it holds.

#include "play/Hash.h"
#include "play/Match.h"
#include "play/Record.h"
#include "people.h"
#include "probe.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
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
      const Move m{device.id(),  index,        tip.hash,
                   seat,         stateHashOf(index, tip.state),
                   Action::Play, Bytes{static_cast<uint8_t>(k >> 8), static_cast<uint8_t>(k)}};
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
    const auto t0 = std::chrono::steady_clock::now();
    for (const auto& [from, b] : *order) {
      const uint64_t before = MatchProbe::stepsApplied(m);
      ASSERT_NE(m.receive(from, b), Receipt::Refused);
      most = std::max(most, MatchProbe::stepsApplied(m) - before);
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const uint64_t all = MatchProbe::stepsApplied(m) - applied;
    std::fprintf(stderr, "%zu records: %zu steps kept, %llu steps applied, at most %llu for one record, %.2f s\n",
                 order->size(), MatchProbe::steps(m) - steps, static_cast<unsigned long long>(all),
                 static_cast<unsigned long long>(most), seconds);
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

} // namespace
} // namespace pp::play
