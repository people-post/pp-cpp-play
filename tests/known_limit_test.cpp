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

Move moveOf(const Bytes& record) {
  return std::get<Move>(*decode(record));
}

// Alice plays at index 1; the chance exchange that decides the winner begins at index 2.
size_t playThree(Fork& f) {
  const uint8_t three = 3;
  EXPECT_TRUE(f.a1->play(std::span(&three, 1)));
  const size_t k = f.take(*f.a1, kAlice);
  for (Match* m : {&*f.a2, &*f.b1, &*f.b2})
    f.give(*m, k);
  return k;
}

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

TEST(KnownLimit, ASeatCommittingFirstSetsTheOutcomeWithASecondCommitment) {
  // Alice commits, a device of Bob's answers and reveals: Alice knows Bob's secret, which is the same on every branch
  // inside the exchange (PL010). She commits again at the same index with a secret she picked, a second device of
  // Bob's that has not held her first commitment answers it, and her reveal there outweighs the first branch.
  std::set<Seat> winners;
  for (uint8_t v = 1; v <= 12; ++v) {
    Fork f(std::make_shared<PlayThenRoll>());
    const size_t played = playThree(f);
    ASSERT_TRUE(f.a1->commit({}));
    f.giveOne(*f.b1, f.take(*f.a1, kAlice));
    ASSERT_TRUE(f.b1->commit({}));
    f.take(*f.b1, kBob);
    ASSERT_EQ(f.b1->due(), Due::Reveal);
    ASSERT_TRUE(f.b1->reveal());
    const size_t revealed1 = f.take(*f.b1, kBob);

    Match x = std::move(*Match::open(f.invitation, kAlice, f.rules, kAlice, seedOf(kAlice, v)));
    for (size_t i = 0; i <= played; ++i)
      f.giveOne(x, i);
    ASSERT_TRUE(x.commit({}));
    const size_t second = f.take(x, kAlice);
    f.giveOne(*f.b2, second);
    ASSERT_TRUE(f.b2->commit({}));
    const size_t bobsCommit = f.take(*f.b2, kBob);
    ASSERT_EQ(f.b2->due(), Due::Reveal);
    ASSERT_TRUE(f.b2->reveal());
    const size_t revealed2 = f.take(*f.b2, kBob);
    EXPECT_EQ(moveOf(f.sent[revealed1].second).payload, moveOf(f.sent[revealed2].second).payload)
        << "Bob's secret is the one Alice already saw";
    f.giveOne(x, bobsCommit);
    f.giveOne(x, revealed2);
    ASSERT_TRUE(x.reveal());
    f.take(x, kAlice);

    winners.insert(everyoneAgrees(f));
    EXPECT_EQ(MatchProbe::logAt(*f.b1, 2), moveHashOf(f.sent[second].second)) << "the second commitment stands";
  }
  EXPECT_EQ(winners.size(), 2u) << "the secret Alice picks decides who wins";
}

TEST(KnownLimit, ASeatCommittingSecondSetsTheOutcomeWithASecondCommitment) {
  // Bob commits first; his commitment is before the fork and binds his secret, so no input to a secret could make it
  // differ between Alice's two commitments. She learns it from his reveal on her first branch and sets the outcome.
  std::set<Seat> winners;
  for (uint8_t v = 1; v <= 12; ++v) {
    Fork f(std::make_shared<PlayThenRoll>());
    playThree(f);
    ASSERT_TRUE(f.b1->commit({}));
    const size_t bobsCommit = f.take(*f.b1, kBob);
    f.give(*f.a1, bobsCommit);
    f.give(*f.b2, bobsCommit);
    ASSERT_TRUE(f.a1->commit({}));
    f.giveOne(*f.b1, f.take(*f.a1, kAlice));
    ASSERT_EQ(f.b1->due(), Due::Reveal);
    ASSERT_TRUE(f.b1->reveal());
    const size_t revealed1 = f.take(*f.b1, kBob);

    Match x = std::move(*Match::open(f.invitation, kAlice, f.rules, kAlice, seedOf(kAlice, v)));
    for (size_t i = 0; i <= bobsCommit; ++i)
      f.giveOne(x, i);
    ASSERT_TRUE(x.commit({}));
    const size_t second = f.take(x, kAlice);
    f.giveOne(*f.b2, second); // b2 has not held Alice's first commitment
    ASSERT_EQ(f.b2->due(), Due::Reveal);
    ASSERT_TRUE(f.b2->reveal());
    const size_t revealed2 = f.take(*f.b2, kBob);
    EXPECT_EQ(moveOf(f.sent[revealed1].second).payload, moveOf(f.sent[revealed2].second).payload)
        << "Bob's secret is the same on both branches";
    f.giveOne(x, revealed2);
    ASSERT_TRUE(x.reveal());
    f.take(x, kAlice);

    winners.insert(everyoneAgrees(f));
    EXPECT_EQ(MatchProbe::logAt(*f.b1, 3), moveHashOf(f.sent[second].second)) << "the second commitment stands";
  }
  EXPECT_EQ(winners.size(), 2u) << "the secret Alice picks decides who wins";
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
