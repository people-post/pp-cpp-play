#pragma once

// The tests' table: devices, each holding a match, and a carrier between them.

#include "play/Match.h"

#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace pp::play::testing {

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

inline const PlayerId kAlice{"alice"}, kBob{"bob"};

// The carrier: every device's outbox goes to every other device, from that device's person. A test may hold records
// back and hand them over in any order.
struct Device {
  PlayerId person;
  std::optional<Match> match;
};

struct Table {
  std::shared_ptr<const Rules> rules;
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

// Alice invites Bob to a match of `rules`; Bob accepts; Alice starts. Who starts comes from their secrets.
inline Table aStartedMatch(std::shared_ptr<const Rules> rules) {
  Table t;
  t.rules = std::move(rules);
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

inline Match& matchOf(Table& t, size_t i) {
  return *t.devices[i]->match;
}

} // namespace pp::play::testing
