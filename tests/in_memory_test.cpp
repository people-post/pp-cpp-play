// A carrier that is a list in memory (PL004): two people at one screen, a person against the computer, and the
// computer against itself; a device that comes later rebuilds the match from what the table keeps.

#include "play/Computer.h"
#include "play/InMemory.h"
#include "play/games/FourInARow.h"
#include "table.h"

#include <gtest/gtest.h>

namespace pp::play {
namespace {

using games::FourInARow;
using testing::kAlice;
using testing::kBob;

struct Screen {
  std::shared_ptr<const Rules> rules = std::make_shared<FourInARow>();
  InMemoryTable table;
  std::unique_ptr<Carrier> aliceCarrier = table.carrierFor(kAlice), bobCarrier = table.carrierFor(kBob);
  std::optional<Match> alice, bob;

  explicit Screen(uint8_t seed) {
    testing::Counting random{seed};
    alice.emplace(std::move(*Match::invite(rules, {kAlice, kBob}, kAlice, {}, random)));
    exchange(*alice, *aliceCarrier);
    const Carried invitation = aliceCarrier->kept(alice->id()).front();
    bob.emplace(std::move(*Match::open(invitation.record, invitation.from, rules, kBob)));
  }
  // Each device takes what the table has and sends what it makes, until both have seen everything: what one sends
  // in answer (the inviter's start) reaches the other on its next turn round.
  void both() {
    for (int round = 0; round < 3; ++round) {
      exchange(*alice, *aliceCarrier);
      exchange(*bob, *bobCarrier);
    }
  }
};

TEST(InMemory, TwoPeopleAtOneScreen) {
  Screen s{1};
  testing::Counting random{9};
  ASSERT_TRUE(s.bob->accept(random));
  s.both();
  ASSERT_TRUE(s.alice->started() && s.bob->started());
  // Each, in turn, takes the rightmost column with room.
  for (int i = 0; i < 42 && !s.alice->outcome(); ++i) {
    Match& mover = s.alice->due() == Due::Play ? *s.alice : *s.bob;
    ASSERT_EQ(mover.due(), Due::Play);
    ASSERT_TRUE(mover.play(mover.rules().moves(mover.state(), mover.self()).back()));
    s.both();
  }
  ASSERT_TRUE(s.alice->outcome());
  EXPECT_EQ(s.alice->outcome(), s.bob->outcome());
  EXPECT_EQ(s.alice->state(), s.bob->state());
}

TEST(InMemory, APersonAgainstTheComputer) {
  Screen s{2};
  testing::Counting random{30};
  Computer computer{random};
  for (int i = 0; i < 200 && !s.alice->outcome(); ++i) {
    if (s.alice->due() == Due::Play) {
      ASSERT_TRUE(s.alice->play(s.alice->rules().moves(s.alice->state(), s.alice->self()).front()));
    }
    computer.act(*s.bob);
    s.both();
  }
  ASSERT_TRUE(s.alice->outcome());
  EXPECT_EQ(s.alice->outcome(), s.bob->outcome());
}

// The computer against itself; the final state, or nothing if the match did not end.
std::optional<Bytes> computerAgainstItself(uint8_t seed) {
  Screen s{seed};
  testing::Counting aliceRandom{static_cast<uint8_t>(seed + 100)}, bobRandom{static_cast<uint8_t>(seed + 200)};
  Computer a{aliceRandom}, b{bobRandom};
  for (int i = 0; i < 200 && !s.alice->outcome(); ++i) {
    a.act(*s.alice);
    b.act(*s.bob);
    s.both();
  }
  if (!s.alice->outcome() || s.alice->outcome() != s.bob->outcome() || s.alice->state() != s.bob->state()) {
    return std::nullopt;
  }
  return s.alice->state();
}

TEST(InMemory, TheComputerAgainstItselfAlwaysEndsAndTheSameSeedPlaysTheSameMatch) {
  for (uint8_t seed = 1; seed <= 20; ++seed) {
    const auto first = computerAgainstItself(seed);
    ASSERT_TRUE(first) << "seed " << int(seed);
    EXPECT_EQ(computerAgainstItself(seed), first) << "seed " << int(seed);
  }
}

TEST(InMemory, ADeviceThatComesLaterRebuildsTheMatchFromTheTable) {
  Screen s{3};
  testing::Counting aliceRandom{40}, bobRandom{50};
  Computer a{aliceRandom}, b{bobRandom};
  for (int i = 0; i < 200 && !s.alice->outcome(); ++i) {
    a.act(*s.alice);
    b.act(*s.bob);
    s.both();
  }
  // Bob's phone, later: everything the table keeps, in the order it keeps it.
  const auto kept = s.bobCarrier->kept(s.alice->id());
  auto phone = Match::open(kept.front().record, kept.front().from, s.rules, kBob);
  ASSERT_TRUE(phone);
  auto carrier = s.table.carrierFor(kBob);
  exchange(*phone, *carrier);
  EXPECT_EQ(phone->state(), s.bob->state());
  EXPECT_EQ(phone->outcome(), s.bob->outcome());
  EXPECT_EQ(phone->due(), Due::Nothing);
}

} // namespace
} // namespace pp::play
