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

TEST(KnownLimit, ASecondCommitmentSetsTheOutcome) {
  // Alice and a device of Bob's commit in the step of commitments; Bob's device reveals: Alice knows Bob's secret,
  // which is the same on every branch built on the step before (PL010). She commits again at the same index with a
  // secret she picked. Bob's one commitment makes a second complete step with it, so nothing more is asked of Bob but
  // a reveal, which a second device of his that holds only that step makes by itself. Alice reveals there and not on
  // the first: only that branch has a complete step of reveals, so it stands.
  std::set<Seat> winners;
  for (uint8_t v = 1; v <= 12; ++v) {
    Fork f(std::make_shared<PlayThenRoll>());
    const size_t played = playThree(f);
    ASSERT_TRUE(f.a1->commit({}));
    f.giveOne(*f.b1, f.take(*f.a1, kAlice));
    ASSERT_TRUE(f.b1->commit({}));
    const size_t bobsCommit = f.take(*f.b1, kBob);
    ASSERT_EQ(f.b1->due(), Due::Reveal);
    ASSERT_TRUE(f.b1->reveal());
    const size_t revealed1 = f.take(*f.b1, kBob);

    Match x = std::move(*Match::open(f.invitation, kAlice, f.rules, kAlice, seedOf(kAlice, v)));
    for (size_t i = 0; i <= played; ++i)
      f.giveOne(x, i);
    ASSERT_TRUE(x.commit({}));
    const size_t second = f.take(x, kAlice);
    f.giveOne(x, bobsCommit);
    f.giveOne(*f.b2, bobsCommit);
    f.giveOne(*f.b2, second); // b2 has not held Alice's first commitment
    ASSERT_EQ(f.b2->due(), Due::Reveal);
    ASSERT_TRUE(f.b2->reveal());
    const size_t revealed2 = f.take(*f.b2, kBob);
    EXPECT_EQ(moveOf(f.sent[revealed1].second).payload, moveOf(f.sent[revealed2].second).payload)
        << "Bob's secret is the one Alice already saw";
    f.giveOne(x, revealed2);
    ASSERT_TRUE(x.reveal());
    f.take(x, kAlice);

    winners.insert(everyoneAgrees(f));
    const std::vector<MoveHash> step = {moveHashOf(f.sent[second].second), moveHashOf(f.sent[bobsCommit].second)};
    EXPECT_EQ(MatchProbe::logAt(*f.b1, 2), stepHashOf(step)) << "the step with the second commitment stands";
  }
  EXPECT_EQ(winners.size(), 2u) << "the secret Alice picks decides who wins";
}

// After the device's restart from what it kept, with every record given again.
Match restarted(Fork& f, const Match& m, const PlayerId& person) {
  Match r = std::move(*Match::resume(f.invitation, m.keep(), f.rules, person, seedOf(person)));
  for (size_t k = 0; k < f.sent.size(); ++k)
    f.giveOne(r, k);
  return r;
}

TEST(KnownLimit, ADeviceThatRevealedDoesNotRevealAgainOnASecondCommitment) {
  // As above, but Alice's second step of commitments has the lower hash, and it reaches the device of Bob's that
  // revealed on the first. A step that is not complete adds no weight, so the log goes over to the lower; the device
  // reveals in an exchange only on the step of commitments it first revealed on, so it is stuck there, after a
  // restart too. Before that rule one device of Bob's was enough to set the outcome.
  int tried = 0;
  for (uint8_t v = 1; v <= 48 && tried < 2; ++v) {
    Fork f(std::make_shared<PlayThenRoll>());
    const size_t played = playThree(f);
    ASSERT_TRUE(f.a1->commit({}));
    const size_t first = f.take(*f.a1, kAlice);
    f.giveOne(*f.b1, first);
    ASSERT_TRUE(f.b1->commit({}));
    const size_t bobsCommit = f.take(*f.b1, kBob);
    ASSERT_TRUE(f.b1->reveal());
    f.take(*f.b1, kBob);

    Match x = std::move(*Match::open(f.invitation, kAlice, f.rules, kAlice, seedOf(kAlice, v)));
    for (size_t i = 0; i <= played; ++i)
      f.giveOne(x, i);
    ASSERT_TRUE(x.commit({}));
    const size_t second = f.take(x, kAlice);
    const MoveHash bob = moveHashOf(f.sent[bobsCommit].second);
    const std::vector<MoveHash> one = {moveHashOf(f.sent[first].second), bob};
    const std::vector<MoveHash> two = {moveHashOf(f.sent[second].second), bob};
    if (!(stepHashOf(two) < stepHashOf(one)))
      continue;
    ++tried;
    f.giveOne(*f.b1, second);
    EXPECT_EQ(MatchProbe::logAt(*f.b1, 2), stepHashOf(two)) << "the log goes over to the lower step";
    EXPECT_EQ(f.b1->due(), Due::Stuck);
    EXPECT_FALSE(f.b1->reveal());
    const Match r = restarted(f, *f.b1, kBob);
    EXPECT_EQ(MatchProbe::logAt(r, 2), stepHashOf(two));
    EXPECT_EQ(r.due(), Due::Stuck) << "after a restart";
  }
  EXPECT_EQ(tried, 2);
}

TEST(KnownLimit, ASealedChoiceIsNotChangedAfterSeeingTheOtherWithOneDeviceOfTheirs) {
  // The same in a sealed exchange: Alice chooses 2, Bob 3, and Bob's device reveals. Alice commits again at the same
  // index on another device, choosing higher, with a step of commitments of the lower hash. Bob's device goes over to
  // it and is stuck: it does not reveal its choice there, and Alice does not win the round she had lost.
  int tried = 0;
  for (uint8_t n = 1; n <= 64 && tried == 0; ++n) {
    const uint8_t c = 4 + n % 6;
    Fork f(std::make_shared<testing::HighCard>(), n);
    const uint8_t two = 2, three = 3;
    ASSERT_TRUE(f.a1->commit(std::span(&two, 1)));
    const size_t first = f.take(*f.a1, kAlice);
    f.giveOne(*f.b1, first);
    ASSERT_TRUE(f.b1->commit(std::span(&three, 1)));
    const size_t bobsCommit = f.take(*f.b1, kBob);
    ASSERT_EQ(f.b1->due(), Due::Reveal);
    ASSERT_TRUE(f.b1->reveal());
    f.take(*f.b1, kBob);

    ASSERT_TRUE(f.a2->commit(std::span(&c, 1)));
    const size_t second = f.take(*f.a2, kAlice);
    const MoveHash bob = moveHashOf(f.sent[bobsCommit].second);
    const std::vector<MoveHash> one = {moveHashOf(f.sent[first].second), bob};
    const std::vector<MoveHash> other = {moveHashOf(f.sent[second].second), bob};
    if (!(stepHashOf(other) < stepHashOf(one)))
      continue;
    ++tried;
    f.giveOne(*f.b1, second);
    EXPECT_EQ(f.b1->due(), Due::Stuck);
    EXPECT_FALSE(f.b1->reveal());
    EXPECT_EQ(restarted(f, *f.b1, kBob).due(), Due::Stuck) << "after a restart";
    for (Match* m : f.all())
      f.give(*m, 0);
    for (Match* m : f.all())
      EXPECT_EQ(m->state(), (Bytes{10, 10, 0, 0})) << "no round is played";
  }
  EXPECT_GT(tried, 0);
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
