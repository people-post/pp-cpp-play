// The window in a chance exchange (docs/KIT.md § The log, known limit; open in pp-specs): what a seat that does not
// follow the kit can do today when the other person has two devices that answer a chance turn by themselves. Each
// test states what the kit does now; when pp-specs decides a rule, the cases it closes turn into tests of that rule.
// The cheating seat is played by a device of Alice's on a seed of her picking, which is what a cheat can do: make
// a commitment whose secret it chose.

#include "fork.h"
#include "games.h"
#include "play/Match.h"
#include "play/Record.h"
#include "probe.h"
#include "table.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <set>
#include <vector>

namespace pp::play {
namespace {

using testing::Fork;
using testing::kAlice;
using testing::kBob;
using testing::PlayThenRoll;
using testing::seedOf;

// Every device given every record: they agree on the winner, whom it returns.
Seat everyoneAgrees(Fork& f) {
  for (Match* m : f.all())
    f.give(*m, 0);
  const Seat w = f.a1->outcome().value().seats.at(0);
  for (Match* m : f.all()) {
    EXPECT_TRUE(m->outcome());
    if (m->outcome()) {
      EXPECT_EQ(m->outcome()->seats.at(0), w);
    }
  }
  return w;
}

TEST(KnownLimit, ASealedChoiceIsNotRevealedByASecondDeviceThatHoldsOnlyTheSecondStep) {
  // For a sealed choice the second device of the other person does not help either: a sealed choice is revealed only
  // by the device that made it, so Bob's second device, holding only Alice's second step of commitments, waits. What a
  // second commitment leaves in a sealed exchange is the stall alone, whatever the number of devices.
  Fork f(std::make_shared<testing::HighCard>());
  const uint8_t two = 2, three = 3, nine = 9;
  ASSERT_TRUE(f.a1->commit(std::span(&two, 1)));
  f.giveOne(*f.b1, f.take(*f.a1, kAlice));
  ASSERT_TRUE(f.b1->commit(std::span(&three, 1)));
  const size_t bobsCommit = f.take(*f.b1, kBob);
  ASSERT_TRUE(f.b1->reveal());
  f.take(*f.b1, kBob);
  ASSERT_TRUE(f.a2->commit(std::span(&nine, 1)));
  const size_t second = f.take(*f.a2, kAlice);
  f.giveOne(*f.b2, bobsCommit);
  f.giveOne(*f.b2, second);
  EXPECT_EQ(f.b2->due(), Due::Nothing) << "it waits for the device that made the choice";
  EXPECT_FALSE(f.b2->reveal());
}

TEST(KnownLimit, ASeatWithTwoOpenMovesBeforeAChanceTurnChoosesBetweenTheirOutcomes) {
  // Alice's two devices play different moves at index 1, as a person on two devices can do honestly. Each of Bob's
  // devices answers the chance exchange on the branch it holds; the secrets differ by branch, so nothing is set, but
  // Alice sees an outcome on each and reveals only on the one she likes: that branch stands.
  int choices = 0;
  for (uint8_t nonce = 1; nonce <= 16; ++nonce) {
    Fork f(std::make_shared<PlayThenRoll>(), nonce);
    const uint8_t three = 3, five = 5;
    const size_t before = f.sent.size();
    ASSERT_TRUE(f.a1->play(std::span(&three, 1)));
    const size_t play1 = f.take(*f.a1, kAlice);
    f.giveOne(*f.b1, play1);
    ASSERT_TRUE(f.a2->play(std::span(&five, 1)));
    const size_t play2 = f.take(*f.a2, kAlice);
    f.giveOne(*f.b2, play2);
    struct Branch {
      Match* alice;
      Match* bob;
      std::vector<size_t> records;
    };
    std::vector<Branch> branches{{&*f.a1, &*f.b1, {play1}}, {&*f.a2, &*f.b2, {play2}}};
    std::vector<Seat> wouldWin;
    for (Branch& br : branches) {
      ASSERT_TRUE(br.bob->commit({}));
      br.records.push_back(f.take(*br.bob, kBob));
      f.giveOne(*br.alice, br.records.back());
      ASSERT_TRUE(br.alice->commit({}));
      br.records.push_back(f.take(*br.alice, kAlice));
      f.giveOne(*br.bob, br.records.back());
      ASSERT_EQ(br.bob->due(), Due::Reveal);
      ASSERT_TRUE(br.bob->reveal());
      br.records.push_back(f.take(*br.bob, kBob));
      f.giveOne(*br.alice, br.records.back());
      ASSERT_EQ(br.alice->due(), Due::Reveal);
      // What Alice's reveal would give, seen before she sends it: another device of hers holding only this branch.
      Match look = std::move(*Match::open(f.invitation, kAlice, f.rules, kAlice, seedOf(kAlice)));
      for (size_t i = 0; i < before; ++i)
        f.giveOne(look, i);
      for (size_t i : br.records)
        f.giveOne(look, i);
      ASSERT_TRUE(look.reveal());
      wouldWin.push_back(look.outcome().value().seats.at(0));
    }
    const size_t pick = wouldWin[0] == 0 ? 0 : 1;
    if (wouldWin[0] != wouldWin[1])
      ++choices;
    ASSERT_TRUE(branches[pick].alice->reveal());
    f.take(*branches[pick].alice, kAlice);

    EXPECT_EQ(everyoneAgrees(f), wouldWin[pick]);
    for (Match* m : f.all())
      EXPECT_EQ(m->state().at(0), pick == 0 ? three : five) << "the branch Alice revealed on stands";
  }
  EXPECT_GT(choices, 0) << "some matches had the two outcomes differ, and Alice took the one she liked";
}

} // namespace
} // namespace pp::play
