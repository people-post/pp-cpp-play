// pp-specs PL017: what the kit needs from its carrier, each requirement with the case that breaks it. Each test plays
// the case against a carrier built to break one requirement, and the same match with the requirement met. A carrier
// built elsewhere can play the same cases against itself.

#include "fork.h"
#include "games.h"
#include "play/Carrier.h"
#include "play/InMemory.h"
#include "play/Match.h"
#include "play/Record.h"
#include "table.h"

#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <set>
#include <vector>

namespace pp::play {
namespace {

using testing::Counting;
using testing::CountToAHundred;
using testing::Fork;
using testing::HighCard;
using testing::kAlice;
using testing::kBob;
using testing::seedOf;

const uint8_t kTwo = 2, kThree = 3, kSeven = 7;

// A second commitment at the same index, after the same step: `real` with another commitment.
Bytes forged(const Bytes& real, uint8_t fill) {
  Move m = std::get<Move>(*decode(real));
  m.payload.assign(32, fill);
  return *encode(m);
}

// Every record sent, kept in one place; each device reaches it through its own carrier, which may break a
// requirement on purpose.
struct Store {
  std::vector<Carried> records;
};

struct Wire final : Carrier {
  Store& store;
  PlayerId person;
  bool loses = false;    // C4 broken: says it took a record and loses it
  bool once = false;     // C3 broken: gives each record once only
  bool reversed = false; // gives records newest first (any order is allowed)
  size_t forgets = 0;    // C5 broken: the first `forgets` records can no longer be had
  mutable std::set<size_t> given;

  Wire(Store& s, PlayerId p) : store(s), person(std::move(p)) {}
  Taken send(const MatchId&, Bytes record) override {
    if (!loses)
      store.records.push_back(Carried{person, std::move(record)});
    return Taken::Yes;
  }
  std::vector<Carried> kept(const MatchId&) const override {
    std::vector<Carried> out;
    for (size_t k = 0; k < store.records.size(); ++k) {
      const size_t i = reversed ? store.records.size() - 1 - k : k;
      if (i < forgets || (once && !given.insert(i).second))
        continue;
      out.push_back(store.records[i]);
    }
    return out;
  }
};

// Alice and Bob count on, each through its own carrier; Bob's second device comes later.
struct Counting2 {
  std::shared_ptr<const Rules> rules = std::make_shared<CountToAHundred>();
  Store store;
  Wire aliceWire{store, kAlice}, bobWire{store, kBob};
  std::optional<Match> alice, bob;
  Bytes invitation;

  Counting2() {
    Counting random{1};
    alice.emplace(std::move(*Match::invite(rules, {kAlice, kBob}, kAlice, {}, seedOf(kAlice), random)));
    exchange(*alice, aliceWire);
    invitation = store.records.front().record;
    bob.emplace(std::move(*Match::open(invitation, kAlice, rules, kBob, seedOf(kBob))));
    EXPECT_TRUE(bob->accept());
    round();
  }
  void round() {
    for (int k = 0; k < 2; ++k) {
      exchange(*bob, bobWire);
      exchange(*alice, aliceWire);
    }
  }
  void count(size_t moves) {
    for (size_t k = 0; k < moves; ++k) {
      Match& mover = alice->due() == Due::Play ? *alice : *bob;
      ASSERT_TRUE(mover.play(Bytes{1}));
      round();
    }
  }
  // Bob's second device, opened now, through `wire`.
  Match later(Wire& wire) {
    Match m = std::move(*Match::open(invitation, kAlice, rules, kBob, seedOf(kBob)));
    for (int k = 0; k < 4; ++k)
      exchange(m, wire);
    return m;
  }
};

TEST(Requirements, C1_ARecordGivenAsAnotherPersonsMakesThatPersonGiveUp) {
  // Alice commits 2 and Bob 3; Bob reveals. A copy of Alice's commitment with another choice, given as Alice's.
  for (const bool forging : {true, false}) {
    Fork f(std::make_shared<HighCard>());
    ASSERT_TRUE(f.a1->commit(std::span(&kTwo, 1)));
    const size_t a = f.take(*f.a1, kAlice);
    f.giveOne(*f.b1, a);
    ASSERT_TRUE(f.b1->commit(std::span(&kThree, 1)));
    f.take(*f.b1, kBob);
    ASSERT_TRUE(f.b1->reveal());
    f.take(*f.b1, kBob);
    if (forging)
      f.sent.emplace_back(kAlice, forged(f.sent[a].second, 9));
    for (Match* m : f.all())
      f.give(*m, 0);
    if (forging)
      EXPECT_EQ(f.a1->outcome(), (Outcome{Outcome::Kind::GaveUp, {0}})) << "Alice played honestly and lost";
    else
      EXPECT_FALSE(f.a1->outcome());
  }
}

TEST(Requirements, C2_ADeviceThatNeverGetsItsPersonsRecordsDoublesThem) {
  // Alice's first device commits 7. When her second never hears of it, she commits there too, with another choice.
  for (const bool reaches : {false, true}) {
    Fork f(std::make_shared<HighCard>());
    ASSERT_TRUE(f.a1->commit(std::span(&kSeven, 1)));
    const size_t c1 = f.take(*f.a1, kAlice);
    if (reaches) {
      f.giveOne(*f.a2, c1);
      EXPECT_FALSE(f.a2->commit(std::span(&kTwo, 1))) << "it holds its seat's commitment: no second";
      continue;
    }
    ASSERT_TRUE(f.a2->commit(std::span(&kTwo, 1)));
    f.take(*f.a2, kAlice);
    ASSERT_TRUE(f.b1->commit(std::span(&kThree, 1)));
    f.take(*f.b1, kBob);
    for (Match* m : f.all())
      f.give(*m, 0);
    for (Match* m : f.all())
      EXPECT_EQ(m->outcome(), (Outcome{Outcome::Kind::GaveUp, {0}}));
  }
}

TEST(Requirements, C3_NothingIsRefusedForNowSoOnePassCatchesUp) {
  // 70 moves; Bob's second device comes later and is given them newest first, once. A device holds every record
  // whatever the log (pp-specs PL018), so C3's case, a record refused for now and never given again, does not arise in
  // this kit: one pass catches up.
  for (const bool again : {false, true}) {
    Counting2 c;
    c.count(70);
    Wire late(c.store, kBob);
    late.reversed = true;
    late.once = !again;
    const Match m = c.later(late);
    EXPECT_EQ(m.length(), c.alice->length()) << (again ? "given again" : "given once");
  }
}

TEST(Requirements, C4_ARecordLostAfterItWasTakenNeverReachesTheOthers) {
  for (const bool loses : {true, false}) {
    Counting2 c;
    c.count(3);
    Match& mover = c.alice->due() == Due::Play ? *c.alice : *c.bob;
    Wire& wire = &mover == &*c.alice ? c.aliceWire : c.bobWire;
    wire.loses = loses;
    ASSERT_TRUE(mover.play(Bytes{1}));
    c.round();
    Match& other = &mover == &*c.alice ? *c.bob : *c.alice;
    if (loses) {
      EXPECT_EQ(other.length() + 1, mover.length());
      EXPECT_EQ(mover.due(), Due::Nothing) << "it waits on a move the other never sees";
      EXPECT_EQ(other.due(), Due::Nothing);
    } else {
      EXPECT_EQ(other.length(), mover.length());
    }
  }
}

TEST(Requirements, C5_ADeviceThatComesLateCannotRebuildFromRecentRecordsAlone) {
  for (const bool forgets : {true, false}) {
    Counting2 c;
    c.count(40);
    Wire late(c.store, kBob);
    late.forgets = forgets ? c.store.records.size() - 10 : 0;
    const Match m = c.later(late);
    if (forgets)
      EXPECT_LT(m.length(), 1u) << "nothing below the recent records: no log at all";
    else
      EXPECT_EQ(m.length(), c.alice->length());
  }
}

TEST(Requirements, C6_ACarrierThatDropsARepeatItReadOffARecordSplitsTheDevices) {
  // Alice's two devices seal different choices before hearing each other: a double. A carrier that reads records
  // drops the second commitment of a seat at an index as a repeat, for Bob's second device only.
  Fork f(std::make_shared<HighCard>());
  ASSERT_TRUE(f.a1->commit(std::span(&kSeven, 1)));
  ASSERT_TRUE(f.a2->commit(std::span(&kTwo, 1)));
  f.take(*f.a1, kAlice);
  const size_t second = f.take(*f.a2, kAlice);
  ASSERT_TRUE(f.b1->commit(std::span(&kThree, 1)));
  f.take(*f.b1, kBob);
  for (size_t k = 0; k < f.sent.size(); ++k) {
    f.giveOne(*f.b1, k);
    if (k != second)
      f.giveOne(*f.b2, k);
  }
  EXPECT_EQ(f.b1->outcome(), (Outcome{Outcome::Kind::GaveUp, {0}}));
  EXPECT_FALSE(f.b2->outcome()) << "Bob's devices disagree on whether the match ended";
  f.giveOne(*f.b2, second);
  EXPECT_EQ(f.b2->outcome(), f.b1->outcome()) << "given the record unread, they agree";
}

TEST(Requirements, C7_WithoutABoundOneSenderMakesEveryoneKeepWithoutEnd) {
  const MatchId match{};
  Store store;
  Wire unbounded(store, kAlice);
  InMemoryTable table;
  auto bounded = table.carrierFor(kAlice);
  size_t refused = 0;
  for (size_t i = 0; i < limit::kPerPerson + 1000; ++i) {
    const Bytes junk{static_cast<uint8_t>(i >> 8), static_cast<uint8_t>(i), 0xee};
    EXPECT_EQ(unbounded.send(match, junk), Taken::Yes) << "a carrier with no bound takes everything";
    refused += bounded->send(match, junk) == Taken::Never ? 1 : 0;
  }
  EXPECT_EQ(store.records.size(), limit::kPerPerson + 1000) << "kept, and every holder of copies keeps them too";
  EXPECT_EQ(bounded->kept(match).size(), limit::kPerPerson);
  EXPECT_EQ(refused, 1000u);
}

} // namespace
} // namespace pp::play
