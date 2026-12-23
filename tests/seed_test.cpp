// Secrets derived from the person's seed (pp-specs PL010; docs/FORMAT.md § Secrets): their bytes; a person's devices
// make one record where they would have made two; any of them reveals chance, only the device that chose reveals a
// sealed choice; a secret names its branch and its choice; a seed that no longer opens a commitment is stuck.

#include "fork.h"
#include "games.h"
#include "play/Computer.h"
#include "play/Match.h"
#include "play/Seed.h"
#include "probe.h"
#include "table.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>

namespace pp::play {
namespace {

using testing::Fork;
using testing::HighCard;
using testing::HighRoll;
using testing::kAlice;
using testing::kBob;
using testing::matchOf;
using testing::seedOf;

Digest digestFromHex(const std::string& hex) {
  Digest d{};
  for (size_t i = 0; i < d.size(); ++i)
    d[i] = static_cast<uint8_t>(std::stoi(hex.substr(2 * i, 2), nullptr, 16));
  return d;
}

Digest filled(uint8_t b) {
  Digest d{};
  d.fill(b);
  return d;
}

Move moveOf(const Bytes& record) {
  return std::get<Move>(*decode(record));
}

Digest secretOf(const Bytes& reveal) {
  Digest d{};
  const Move m = moveOf(reveal);
  std::copy_n(m.payload.begin(), d.size(), d.begin());
  return d;
}

// The commitment's formula (docs/FORMAT.md § Values made from secrets), worked out here.
Digest commitment(const MatchId& match, uint64_t exchange, Seat seat, const Digest& secret,
                  std::span<const uint8_t> choice) {
  uint8_t ex[8];
  for (int i = 0; i < 8; ++i)
    ex[i] = static_cast<uint8_t>(exchange >> (56 - 8 * i));
  return labelledHash(label::kCommit, {match.bytes, ex, std::span(&seat, 1), secret, choice});
}

TEST(Seed, ASecretIsHmacSha256UnderTheSeedOfTheLabelThePurposeAndWhatItIsFor) {
  // Worked out apart from the kit: HMAC-SHA-256(key = seed, "pp-play-derive-v1" ‖ u8 purpose ‖ fields).
  Seed seed;
  for (size_t i = 0; i < seed.bytes.size(); ++i)
    seed.bytes[i] = static_cast<uint8_t>(i);
  const MatchId match{filled(0x22)};
  const MoveHash previous{filled(0x33)};
  const uint8_t seven = 7;
  EXPECT_EQ(startSecret(seed, filled(0x11)),
            digestFromHex("c54a946d02afc88e43cf805a1d45e5827690279ae53829d23837d7d4f520c3ce"));
  EXPECT_EQ(acceptanceSecret(seed, match, 1),
            digestFromHex("9cda5a851aeb9013baf3725ac0033b588e3626d1cd2dba6512e8a12d905fbd64"));
  EXPECT_EQ(exchangeSecret(seed, match, 5, previous, 1, {}),
            digestFromHex("6bf6aa8d8e3224b378ef15eeff4a7085203182cda2b20fd4fcd89be490314b10"));
  EXPECT_EQ(exchangeSecret(seed, match, 5, previous, 1, std::span(&seven, 1)),
            digestFromHex("d9420f305456ff1857cbc789585796dd82860424c821cc12644ca9be032ed1f1"));
}

TEST(Seed, APersonsDevicesMakeOneAcceptanceOneStartAndOneCommitmentForChance) {
  auto rules = std::make_shared<HighRoll>();
  testing::Counting random{1};
  auto a1 = Match::invite(rules, {kAlice, kBob}, kAlice, {}, seedOf(kAlice), random);
  ASSERT_TRUE(a1);
  const Bytes invitation = a1->takeOutbox().front();
  auto a2 = Match::open(invitation, kAlice, rules, kAlice, seedOf(kAlice));
  auto b1 = Match::open(invitation, kAlice, rules, kBob, seedOf(kBob));
  auto b2 = Match::open(invitation, kAlice, rules, kBob, seedOf(kBob));
  ASSERT_TRUE(a2 && b1 && b2);
  ASSERT_TRUE(b1->accept());
  ASSERT_TRUE(b2->accept());
  const Bytes acceptance = b1->takeOutbox().front();
  EXPECT_EQ(b2->takeOutbox().front(), acceptance);
  // Either of Alice's devices starts, and both make the same start.
  a1->receive(kBob, acceptance);
  a2->receive(kBob, acceptance);
  const Bytes start = a1->takeOutbox().front();
  EXPECT_EQ(a2->takeOutbox().front(), start);
  for (Match* m : {&*b1, &*b2})
    EXPECT_EQ(m->receive(kAlice, start), Receipt::Taken);
  ASSERT_TRUE(a1->commit({}));
  ASSERT_TRUE(a2->commit({}));
  EXPECT_EQ(a1->takeOutbox().front(), a2->takeOutbox().front());
}

TEST(Seed, AnyDeviceOfThePersonRevealsAChanceSecret) {
  Fork f(std::make_shared<HighRoll>());
  ASSERT_TRUE(f.a1->commit({}));
  f.take(*f.a1, kAlice);
  f.give(*f.b1, 0);
  ASSERT_TRUE(f.b1->commit({}));
  f.take(*f.b1, kBob);
  // Alice's other device never committed: it derives the secret and reveals.
  f.give(*f.a2, 0);
  ASSERT_EQ(f.a2->due(), Due::Reveal);
  ASSERT_TRUE(f.a2->reveal());
  f.take(*f.a2, kAlice);
  f.give(*f.b2, 0);
  ASSERT_TRUE(f.b2->reveal());
  f.take(*f.b2, kBob);
  for (Match* m : f.all())
    f.give(*m, 0);
  for (Match* m : f.all()) {
    ASSERT_TRUE(m->outcome());
    EXPECT_EQ(m->outcome(), f.a2->outcome());
  }
}

TEST(Seed, ASealedChoiceIsRevealedOnlyByTheDeviceThatMadeIt) {
  Fork f(std::make_shared<HighCard>());
  const uint8_t seven = 7, three = 3;
  ASSERT_TRUE(f.a1->commit(std::span(&seven, 1)));
  f.take(*f.a1, kAlice);
  f.give(*f.b1, 0);
  ASSERT_TRUE(f.b1->commit(std::span(&three, 1)));
  f.take(*f.b1, kBob);
  f.give(*f.a2, 0);
  // The other device does not hold the choice: it waits for the one that does.
  EXPECT_EQ(f.a2->due(), Due::Nothing);
  EXPECT_FALSE(f.a2->reveal());
  f.give(*f.a1, 0);
  ASSERT_EQ(f.a1->due(), Due::Reveal);
  ASSERT_TRUE(f.a1->reveal());
}

TEST(Seed, OneSeatsTwoSealedChoicesAtOneIndexHaveSecretsOfTheirOwn) {
  // Alice's two devices choose differently at one place. Once one choice is revealed, its secret does not open the
  // other's commitment, whatever the choice tried with it.
  Fork f(std::make_shared<HighCard>());
  const uint8_t seven = 7, two = 2;
  ASSERT_TRUE(f.a1->commit(std::span(&seven, 1)));
  ASSERT_TRUE(f.a2->commit(std::span(&two, 1)));
  const Move m1 = moveOf(f.a1->takeOutbox().front()), m2 = moveOf(f.a2->takeOutbox().front());
  ASSERT_EQ(m1.index, m2.index);
  EXPECT_NE(m1.payload, m2.payload);
  const MoveHash previous = m1.previous;
  const Digest s7 = exchangeSecret(seedOf(kAlice), f.a1->id(), m1.index, previous, 0, std::span(&seven, 1));
  const Digest c7 = commitment(f.a1->id(), m1.index, 0, s7, std::span(&seven, 1));
  ASSERT_TRUE(std::equal(c7.begin(), c7.end(), m1.payload.begin())) << "the secret of the seven opens its commitment";
  for (uint8_t choice = 0; choice <= 9; ++choice) {
    const Digest c = commitment(f.a1->id(), m2.index, 0, s7, std::span(&choice, 1));
    EXPECT_FALSE(std::equal(c.begin(), c.end(), m2.payload.begin())) << "choice " << int(choice);
  }
}

TEST(Seed, ASecretRevealedOnABranchThatLostAtAForkBeforeItsExchangeIsNotTheSeatsSecretOnTheOther) {
  // The fork is before the exchange: Alice's two devices play different moves at index 1. On each branch a device of
  // each person then commits and reveals in the chance exchange that begins at index 2. The two branches weigh the
  // same, so the lower hash at index 1 stands, and the devices that played the other branch go over to it. Alice's
  // secret on that branch is not the one she revealed on the branch that lost: a secret names the move before its
  // exchange (pp-specs PL010). (Across a fork inside an exchange a seat's secret is the same.)
  Fork f(std::make_shared<testing::PlayThenRoll>());
  ASSERT_EQ(f.a1->turn().seats, std::vector<Seat>{0});
  const uint8_t three = 3, five = 5;
  ASSERT_TRUE(f.a1->play(std::span(&three, 1)));
  ASSERT_TRUE(f.a2->play(std::span(&five, 1)));
  const size_t m1 = f.take(*f.a1, kAlice), m2 = f.take(*f.a2, kAlice);
  const bool firstLower = moveHashOf(f.sent[m1].second) < moveHashOf(f.sent[m2].second);
  const uint8_t lowMove = firstLower ? three : five;
  struct Branch {
    Bytes commit, reveal; // Alice's
  };
  // One branch, played by Alice's device `a` (which made the move at index 1, `first`) and Bob's device `b`.
  auto playBranch = [&](Match& a, Match& b, size_t first) {
    f.giveOne(b, first);
    EXPECT_TRUE(b.commit({}));
    f.giveOne(a, f.take(b, kBob));
    EXPECT_TRUE(a.commit({}));
    const size_t commit = f.take(a, kAlice);
    f.giveOne(b, commit);
    EXPECT_TRUE(a.reveal());
    const size_t reveal = f.take(a, kAlice);
    f.giveOne(b, reveal);
    EXPECT_TRUE(b.reveal());
    f.giveOne(a, f.take(b, kBob));
    EXPECT_TRUE(a.outcome() && b.outcome());
    return Branch{f.sent[commit].second, f.sent[reveal].second};
  };
  // The higher branch is played first, to its end; then the lower.
  const Branch onHigh = firstLower ? playBranch(*f.a2, *f.b1, m2) : playBranch(*f.a1, *f.b1, m1);
  const Branch onLow = firstLower ? playBranch(*f.a1, *f.b2, m1) : playBranch(*f.a2, *f.b2, m2);
  EXPECT_EQ(moveOf(onHigh.commit).index, moveOf(onLow.commit).index) << "the same place on each branch";
  EXPECT_NE(moveOf(onHigh.commit).payload, moveOf(onLow.commit).payload);
  EXPECT_NE(secretOf(onHigh.reveal), secretOf(onLow.reveal));
  // Every device, and a fresh one, given both branches, holds the lower.
  auto fresh = Match::open(f.invitation, kAlice, f.rules, kBob, seedOf(kBob));
  ASSERT_TRUE(fresh);
  std::vector<Match*> devices = f.all();
  devices.push_back(&*fresh);
  for (Match* m : devices)
    f.give(*m, 0);
  for (Match* m : devices) {
    EXPECT_EQ(m->length(), 4u); // the start, Alice's move, the step of commitments, the step of reveals
    EXPECT_EQ(m->state().at(0), lowMove);
    EXPECT_EQ(m->outcome(), fresh->outcome());
    EXPECT_TRUE(MatchProbe::settlesAsFromZero(*m));
  }
}

TEST(Seed, ADeviceWhoseSeedNoLongerOpensItsOwnCommitmentIsStuck) {
  // After a change of the account's key the product hands in another seed (pp-specs PL010). A seat that waits on one of
  // its own secrets cannot go on: chance on any device of the person, a sealed choice on the device that made it.
  const Seed other = seedOf(kAlice, 9);
  for (const bool sealed : {false, true}) {
    auto t = testing::aStartedMatch(sealed ? std::shared_ptr<const Rules>(std::make_shared<HighCard>())
                                           : std::make_shared<HighRoll>());
    const uint8_t seven = 7, three = 3;
    ASSERT_TRUE(matchOf(t, 0).commit(sealed ? std::span(&seven, 1) : std::span<const uint8_t>{}));
    ASSERT_TRUE(matchOf(t, 1).commit(sealed ? std::span(&three, 1) : std::span<const uint8_t>{}));
    t.deliver();
    auto changed = Match::resume(t.invitation, matchOf(t, 0).keep(), t.rules, kAlice, other);
    ASSERT_TRUE(changed);
    for (const auto& [from, bytes] : t.sent)
      changed->receive(from, bytes);
    EXPECT_EQ(changed->due(), Due::Stuck) << (sealed ? "sealed" : "chance");
    EXPECT_FALSE(changed->reveal());
    // The computer player gives up for it.
    testing::Counting random{1};
    Computer computer{random};
    ASSERT_TRUE(computer.act(*changed));
    EXPECT_EQ(changed->outcome(), (Outcome{Outcome::Kind::GaveUp, {0}}));
  }
}

TEST(Seed, AnInviterWhoseSeedNoLongerOpensTheStartDoesNotStart) {
  auto rules = std::make_shared<HighRoll>();
  testing::Counting random{1};
  auto alice = Match::invite(rules, {kAlice, kBob}, kAlice, {}, seedOf(kAlice), random);
  ASSERT_TRUE(alice);
  const Bytes invitation = alice->takeOutbox().front();
  auto changed = Match::resume(invitation, alice->keep(), rules, kAlice, seedOf(kAlice, 9));
  ASSERT_TRUE(changed);
  auto bob = Match::open(invitation, kAlice, rules, kBob, seedOf(kBob));
  ASSERT_TRUE(bob->accept());
  changed->receive(kBob, bob->takeOutbox().front());
  EXPECT_FALSE(changed->hasOutbox()) << "no start is made";
  EXPECT_FALSE(changed->started());
  EXPECT_EQ(changed->due(), Due::Stuck);
  Computer computer{random};
  EXPECT_FALSE(computer.act(*changed)) << "nothing to give up before the start";
}

} // namespace
} // namespace pp::play
