// A device that restarts (docs/KIT.md § What a product keeps): the bytes a match keeps, stored before anything is
// sent, and the match opened again from them while the carrier's records come in again.

#include "games.h"
#include "play/InMemory.h"
#include "play/games/FourInARow.h"
#include "play/Match.h"
#include "probe.h"
#include "table.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <set>
#include <vector>

namespace pp::play {
namespace {

using testing::Counting;
using testing::HighCard;
using testing::kAlice;
using testing::kBob;

// A player's phone: its match, what the product stored for it, and the table it reaches the others through.
struct Phone {
  PlayerId person;
  std::unique_ptr<Carrier> carrier;
  std::optional<Match> match;
  Bytes stored;

  bool store(std::span<const uint8_t> kept) {
    stored.assign(kept.begin(), kept.end());
    return true;
  }
  void exchange() {
    ASSERT_TRUE(play::exchange(*match, *carrier, [this](std::span<const uint8_t> kept) { return store(kept); }));
  }
  void die() { match.reset(); }
};

struct Table {
  std::shared_ptr<const Rules> rules;
  InMemoryTable table;
  Phone alice{kAlice, table.carrierFor(kAlice), std::nullopt, {}};
  Phone bob{kBob, table.carrierFor(kBob), std::nullopt, {}};
  Bytes invitation;

  explicit Table(std::shared_ptr<const Rules> r) : rules(std::move(r)) {
    Counting random{1};
    auto m = Match::invite(rules, {kAlice, kBob}, kAlice, {}, random);
    EXPECT_TRUE(m);
    alice.match.emplace(std::move(*m));
    alice.exchange();
    invitation = alice.carrier->kept(alice.match->id()).front().record;
    auto opened = Match::open(invitation, kAlice, rules, kBob);
    EXPECT_TRUE(opened);
    bob.match.emplace(std::move(*opened));
  }
  void resume(Phone& p) {
    auto m = Match::resume(invitation, p.stored, rules, p.person);
    ASSERT_TRUE(m) << m.error().message;
    p.match.emplace(std::move(*m));
  }
  void both() {
    for (int round = 0; round < 3; ++round) {
      alice.exchange();
      bob.exchange();
    }
  }
  void start() {
    Counting random{50};
    ASSERT_TRUE(bob.match->accept(random));
    both();
    ASSERT_TRUE(alice.match->started());
    ASSERT_TRUE(bob.match->started());
  }
  size_t onTable() const { return alice.carrier->kept(alice.match->id()).size(); }
};

const uint8_t kSeven = 7, kThree = 3;

void expectRoundPlayed(Table& t) {
  for (Phone* p : {&t.alice, &t.bob}) {
    EXPECT_EQ(p->match->state(), (Bytes{10, 10, 1, 0})) << p->person.value;
    EXPECT_TRUE(MatchProbe::settlesAsFromZero(*p->match));
  }
}

TEST(Resume, BetweenACommitAndItsReveal) {
  Table t(std::make_shared<HighCard>());
  t.start();
  Counting secret{60};
  ASSERT_TRUE(t.alice.match->commit(std::span(&kSeven, 1), secret));
  t.alice.exchange();
  t.alice.die();
  t.resume(t.alice);
  t.both();
  Counting bobSecret{70};
  ASSERT_TRUE(t.bob.match->commit(std::span(&kThree, 1), bobSecret));
  t.both();
  ASSERT_EQ(t.alice.match->due(), Due::Reveal);
  ASSERT_TRUE(t.alice.match->reveal());
  ASSERT_TRUE(t.bob.match->reveal());
  t.both();
  expectRoundPlayed(t);
}

TEST(Resume, AnInviterBeforeIndexZero) {
  Table t(std::make_shared<HighCard>());
  t.alice.die();
  Counting random{50};
  ASSERT_TRUE(t.bob.match->accept(random));
  t.bob.exchange();
  t.resume(t.alice);
  t.both();
  EXPECT_TRUE(t.alice.match->started());
  EXPECT_TRUE(t.bob.match->started());
  EXPECT_EQ(t.alice.match->state(), t.bob.match->state());
}

TEST(Resume, ADeviceThatDiedBetweenStoringAndSendingSendsTheSameAgain) {
  Table t(std::make_shared<HighCard>());
  t.start();
  Counting secret{60};
  ASSERT_TRUE(t.alice.match->commit(std::span(&kSeven, 1), secret));
  // What exchange does, cut short: stored, taken, and the device dies before the carrier has it.
  (void)t.alice.store(t.alice.match->keep());
  (void)t.alice.match->takeOutbox();
  t.alice.die();
  t.resume(t.alice);
  t.both();
  Counting bobSecret{70};
  ASSERT_TRUE(t.bob.match->commit(std::span(&kThree, 1), bobSecret));
  t.both();
  ASSERT_TRUE(t.alice.match->reveal());
  ASSERT_TRUE(t.bob.match->reveal());
  t.both();
  expectRoundPlayed(t);
}

TEST(Resume, AfterARoundThatMadeACommitmentAgainForALaterExchange) {
  // Alice's commit loses the exchange's first index to Bob's draw offer (a secret is found that makes it so); her
  // exchange makes it again for the next index and sends it, and the device dies right after that round.
  for (uint8_t seed = 1;; ++seed) {
    ASSERT_LT(seed, 64) << "no secret found that loses to the draw offer";
    Table t(std::make_shared<HighCard>());
    t.start();
    Counting secret{seed};
    ASSERT_TRUE(t.alice.match->commit(std::span(&kSeven, 1), secret));
    ASSERT_TRUE(t.bob.match->offerDraw());
    (void)t.alice.store(t.alice.match->keep());
    const Bytes commit = t.alice.match->takeOutbox().front();
    const Bytes offer = t.bob.match->takeOutbox().front();
    if (!(moveHashOf(offer) < moveHashOf(commit)))
      continue;
    t.alice.carrier->send(t.alice.match->id(), commit);
    t.bob.carrier->send(t.bob.match->id(), offer);
    const size_t before = t.onTable();
    t.alice.exchange(); // takes the offer, makes the commit again, stores, sends
    ASSERT_GT(t.onTable(), before);
    t.alice.die();
    t.resume(t.alice);
    t.both();
    Counting bobSecret{200};
    ASSERT_TRUE(t.bob.match->commit(std::span(&kThree, 1), bobSecret));
    t.both();
    ASSERT_TRUE(t.alice.match->reveal());
    ASSERT_TRUE(t.bob.match->reveal());
    t.both();
    expectRoundPlayed(t);
    return;
  }
}

TEST(Resume, ARevealThatEndedTheExchangeAndLostItsIndexIsMadeAgainWithoutTheSecret) {
  // Bob has revealed; Alice's reveal ends the exchange while Bob, not having seen it, offers a draw at the same
  // index, and the offer wins it. Alice's reveal is made again from its own record, on a live device whose secrets
  // are forgotten and on one resumed from what it stored.
  for (const bool resumed : {false, true}) {
    bool found = false;
    for (uint8_t seed = 1; seed < 64 && !found; ++seed) {
      Table t(std::make_shared<HighCard>());
      t.start();
      Counting secret{seed}, bobSecret{200};
      ASSERT_TRUE(t.alice.match->commit(std::span(&kSeven, 1), secret));
      ASSERT_TRUE(t.bob.match->commit(std::span(&kThree, 1), bobSecret));
      t.both();
      ASSERT_TRUE(t.bob.match->reveal());
      t.both();
      ASSERT_TRUE(t.alice.match->reveal());
      ASSERT_TRUE(t.bob.match->offerDraw());
      const Bytes offer = t.bob.match->takeOutbox().front();
      (void)t.alice.store(t.alice.match->keep());
      const Bytes reveal = t.alice.match->takeOutbox().front();
      if (!(moveHashOf(offer) < moveHashOf(reveal)))
        continue;
      found = true;
      t.alice.carrier->send(t.alice.match->id(), reveal);
      t.bob.carrier->send(t.bob.match->id(), offer);
      if (resumed) {
        t.alice.die();
        t.resume(t.alice);
      }
      MatchProbe::forgetSecrets(*t.alice.match);
      t.both();
      expectRoundPlayed(t);
      EXPECT_FALSE(t.alice.match->drawOffer());
    }
    ASSERT_TRUE(found) << "no secret found that loses to the draw offer";
  }
}

TEST(Resume, SecretsAnotherDeviceOfThePersonMadeUnusableAreDropped) {
  // Both of Alice's devices commit in every one of a hundred chance exchanges, as a product does by itself; only one
  // commitment of her seat stands in each, so the other device never reveals its secret. Those go once the log shows
  // for good they cannot be used: the device keeps few, can always commit, and what it keeps always resumes.
  auto rules = std::make_shared<testing::ChanceRounds>();
  InMemoryTable table;
  Counting random{1};
  auto invited = Match::invite(rules, {kAlice, kBob}, kAlice, {}, random);
  ASSERT_TRUE(invited);
  std::vector<Phone> phones;
  phones.push_back(Phone{kAlice, table.carrierFor(kAlice), std::move(*invited), {}});
  phones[0].exchange();
  const Bytes invitation = phones[0].carrier->kept(phones[0].match->id()).front().record;
  for (const PlayerId& person : {kAlice, kBob}) {
    auto opened = Match::open(invitation, kAlice, rules, person);
    ASSERT_TRUE(opened);
    phones.push_back(Phone{person, table.carrierFor(person), std::move(*opened), {}});
  }
  Counting secrets{100};
  ASSERT_TRUE(phones[2].match->accept(secrets));
  auto round = [&] {
    for (int k = 0; k < 3; ++k)
      for (Phone& p : phones)
        p.exchange();
  };
  round();
  size_t largest = 0;
  for (int i = 0; i < 300 && !phones[2].match->outcome(); ++i) {
    for (Phone& p : phones) {
      if (p.match->due() == Due::Commit) {
        ASSERT_TRUE(p.match->commit({}, secrets)) << p.person.value << " in round " << i;
      }
    }
    round();
    for (Phone& p : phones) {
      if (p.match->due() == Due::Reveal)
        (void)p.match->reveal(); // the device whose commitment did not stand has nothing to reveal
    }
    round();
    for (Phone& p : phones) {
      largest = std::max(largest, MatchProbe::secrets(*p.match));
      ASSERT_TRUE(Match::resume(invitation, p.match->keep(), rules, p.person)) << "round " << i;
    }
  }
  ASSERT_TRUE(phones[2].match->outcome());
  EXPECT_EQ(phones[0].match->state(), Bytes{100});
  EXPECT_EQ(phones[1].match->state(), Bytes{100});
  EXPECT_LE(largest, 3u);
}

TEST(Resume, ACommitRightAfterResumeBesideOneStillInTheOutboxCanBeRevealedWhicheverStands) {
  // Misuse: after resuming, the product lets the player commit before exchanging, while the commitment made before
  // the restart is still in the outbox. Both reach the same index; whichever stands, this device holds its secret.
  const uint8_t two = 2;
  std::set<std::pair<uint8_t, uint8_t>> outcomes; // the points after the round
  for (uint8_t seed = 1; seed <= 12; ++seed) {
    Table t(std::make_shared<HighCard>());
    t.start();
    Counting secret{seed};
    ASSERT_TRUE(t.alice.match->commit(std::span(&kSeven, 1), secret));
    (void)t.alice.store(t.alice.match->keep());
    (void)t.alice.match->takeOutbox(); // died before sending
    t.alice.die();
    t.resume(t.alice);
    for (const Carried& c : t.alice.carrier->kept(t.alice.match->id())) // records in, nothing sent yet
      (void)t.alice.match->receive(c.from, c.record);
    ASSERT_TRUE(t.alice.match->commit(std::span(&two, 1), secret));
    t.both();
    Counting bobSecret{200};
    ASSERT_TRUE(t.bob.match->commit(std::span(&kThree, 1), bobSecret));
    t.both();
    ASSERT_TRUE(t.alice.match->reveal()) << "seed " << int(seed);
    ASSERT_TRUE(t.bob.match->reveal());
    t.both();
    EXPECT_EQ(t.alice.match->state(), t.bob.match->state());
    outcomes.insert({t.alice.match->state()[2], t.alice.match->state()[3]});
  }
  EXPECT_EQ(outcomes.size(), 2u) << "both commitments stood in some seed"; // 7 beats 3 (1, 0); 2 loses (0, 1)
}

TEST(Resume, AStoreThatFailsSendsNothingAndTheNextExchangeSendsTheSame) {
  Table t(std::make_shared<HighCard>());
  t.start();
  Counting secret{60};
  ASSERT_TRUE(t.alice.match->commit(std::span(&kSeven, 1), secret));
  const size_t before = t.onTable();
  const auto failed = exchange(*t.alice.match, *t.alice.carrier, [](std::span<const uint8_t>) { return false; });
  EXPECT_FALSE(failed);
  EXPECT_EQ(t.onTable(), before);
  EXPECT_TRUE(t.alice.match->hasOutbox());
  t.alice.exchange();
  EXPECT_EQ(t.onTable(), before + 1);
  EXPECT_FALSE(t.alice.match->hasOutbox());
}

// Four devices at one match, records handed by hand: Alice's two and Bob's two.
struct Fork {
  std::shared_ptr<const Rules> rules;
  std::vector<std::pair<PlayerId, Bytes>> sent; // every record, with its sender
  Bytes invitation;
  std::optional<Match> a1, a2, b1, b2;

  explicit Fork(std::shared_ptr<const Rules> r) : rules(std::move(r)) {
    Counting random{1};
    a1.emplace(std::move(*Match::invite(rules, {kAlice, kBob}, kAlice, {}, random)));
    invitation = a1->takeOutbox().front();
    a2.emplace(std::move(*Match::open(invitation, kAlice, rules, kAlice)));
    b1.emplace(std::move(*Match::open(invitation, kAlice, rules, kBob)));
    b2.emplace(std::move(*Match::open(invitation, kAlice, rules, kBob)));
    Counting accept{100};
    EXPECT_TRUE(b1->accept(accept));
    take(*b1, kBob);
    give(*a1, 0);
    take(*a1, kAlice); // the start
    for (Match* m : {&*a2, &*b1, &*b2})
      give(*m, 0);
  }
  // The device's outbox, sent; the record's index in `sent` of the last one.
  size_t take(Match& m, const PlayerId& person) {
    for (Bytes& b : m.takeOutbox())
      sent.emplace_back(person, std::move(b));
    return sent.size() - 1;
  }
  // Every record sent from `from` on, to `m`.
  void give(Match& m, size_t from) {
    for (size_t k = from; k < sent.size(); ++k)
      m.receive(sent[k].first, sent[k].second);
  }
  void giveOne(Match& m, size_t k) { m.receive(sent[k].first, sent[k].second); }
  std::vector<Match*> all() { return {&*a1, &*a2, &*b1, &*b2}; }
};

TEST(Resume, ALostCommitThatALaterBuildCanStillPutOnTheLogKeepsItsSecret) {
  // Alice's two devices commit at one index: X (the lower hash) and P. Bob's first device builds on P, so P stands
  // where both are held; Bob's second, offline, builds on X, and when that arrives both are built on and X, the lower
  // hash, stands. The device that made X keeps its secret through a resume in between, in either order of arrival.
  for (const bool buildOnPFirst : {true, false}) {
    Fork f(std::make_shared<testing::ChanceRounds>());
    Counting r1{10}, r2{20}, rb{30};
    ASSERT_TRUE(f.a1->commit({}, r1));
    ASSERT_TRUE(f.a2->commit({}, r2));
    const size_t c1 = f.take(*f.a1, kAlice), c2 = f.take(*f.a2, kAlice);
    const bool firstLower = moveHashOf(f.sent[c1].second) < moveHashOf(f.sent[c2].second);
    Match& low = firstLower ? *f.a1 : *f.a2;
    const size_t x = firstLower ? c1 : c2, p = firstLower ? c2 : c1;
    f.giveOne(*f.b1, p);
    ASSERT_TRUE(f.b1->commit({}, rb));
    const size_t onP = f.take(*f.b1, kBob);
    f.giveOne(*f.b2, x);
    ASSERT_TRUE(f.b2->commit({}, rb));
    const size_t onX = f.take(*f.b2, kBob);

    f.giveOne(low, p);
    f.giveOne(low, buildOnPFirst ? onP : onX);
    // The device restarts from what it keeps now.
    auto again = Match::resume(f.invitation, low.keep(), f.rules, kAlice);
    ASSERT_TRUE(again);
    low = std::move(*again);
    f.give(low, 0);
    f.giveOne(low, buildOnPFirst ? onX : onP);
    for (Match* m : f.all()) {
      f.give(*m, 0);
      f.take(*m, m->self() == 0 ? kAlice : kBob);
    }
    // X stands for Alice's seat: only the device that made it can reveal, and does.
    ASSERT_EQ(low.due(), Due::Reveal);
    ASSERT_TRUE(low.reveal()) << (buildOnPFirst ? "built on P first" : "built on X first");
    f.take(low, kAlice);
    for (Match* m : {&*f.b1, &*f.b2}) {
      f.give(*m, 0);
      if (m->due() == Due::Reveal && m->reveal())
        f.take(*m, kBob);
    }
    for (Match* m : f.all())
      f.give(*m, 0);
    for (Match* m : f.all())
      EXPECT_EQ(m->state(), Bytes{1});
  }
}

TEST(Resume, KnownBehaviourALateSecondBuildOnTheLowerOfTwoMovesRewindsTheLog) {
  // Known behaviour of the tie rule, kept here as a test so a change to it is seen (docs/KIT.md § When a move is
  // final). Alice's two devices play different columns at one index; Bob builds on the higher-hash one and seven more
  // moves follow on it. Then a move of Bob's other device, built on the lower-hash one while it was offline, arrives:
  // both are built on, the lower hash stands, and the log from that index is replaced.
  Fork f(std::make_shared<games::FourInARow>());
  const Seat aliceSeat = 0;
  // Alice moves first or Bob does; either way the fork is at Alice's first move.
  if (f.a1->turn().seats.at(0) != aliceSeat) {
    const uint8_t col = 6;
    ASSERT_TRUE(f.b1->play(std::span(&col, 1)));
    f.take(*f.b1, kBob);
    for (Match* m : {&*f.a1, &*f.a2, &*f.b2})
      f.give(*m, 0);
  }
  const uint64_t k = f.a1->length();
  const uint8_t c0 = 0, c1 = 1;
  ASSERT_TRUE(f.a1->play(std::span(&c0, 1)));
  ASSERT_TRUE(f.a2->play(std::span(&c1, 1)));
  const size_t m1 = f.take(*f.a1, kAlice), m2 = f.take(*f.a2, kAlice);
  const bool firstLower = moveHashOf(f.sent[m1].second) < moveHashOf(f.sent[m2].second);
  const size_t x = firstLower ? m1 : m2, p = firstLower ? m2 : m1;
  Match& high = firstLower ? *f.a2 : *f.a1;
  // Bob's second device sees only X and answers it, then goes offline.
  f.giveOne(*f.b2, x);
  const uint8_t c3 = 3;
  ASSERT_TRUE(f.b2->play(std::span(&c3, 1)));
  const size_t onX = f.take(*f.b2, kBob);
  // Bob's first device sees only P and answers it; Alice (the device that made P) and Bob play seven more moves.
  f.giveOne(*f.b1, p);
  const uint8_t cols[] = {2, 4, 2, 4, 5, 5, 5};
  const size_t before = f.sent.size();
  for (int i = 0; i < 7; ++i) {
    Match& mover = i % 2 == 0 ? *f.b1 : high;
    ASSERT_TRUE(mover.play(std::span(&cols[i], 1))) << i;
    f.take(mover, i % 2 == 0 ? kBob : kAlice);
    f.give(i % 2 == 0 ? high : *f.b1, before);
  }
  ASSERT_EQ(high.length(), k + 8);
  ASSERT_EQ(f.b1->length(), k + 8);
  // Bob's offline device comes back with its move on X.
  for (Match* m : {&high, &*f.b1}) {
    f.giveOne(*m, x);
    f.giveOne(*m, onX);
  }
  // Both moves at k are built on by Bob; X has the lower hash and stands: the seven moves after it are gone.
  for (Match* m : {&high, &*f.b1}) {
    EXPECT_EQ(m->length(), k + 2);
    EXPECT_TRUE(MatchProbe::settlesAsFromZero(*m));
  }
}

TEST(Resume, FromAnOlderCopyLosesOnlyWhatCameAfterIt) {
  Table t(std::make_shared<HighCard>());
  t.start();
  const Bytes older = t.alice.match->keep();
  Counting secret{60}, bobSecret{70};
  ASSERT_TRUE(t.alice.match->commit(std::span(&kSeven, 1), secret));
  ASSERT_TRUE(t.bob.match->commit(std::span(&kThree, 1), bobSecret));
  t.both();
  const size_t before = t.onTable();
  t.alice.stored = older; // a backup from before the commit
  t.alice.die();
  t.resume(t.alice);
  t.both();
  // The match rebuilds as it was, and nothing new is made at an index others built on.
  EXPECT_EQ(t.onTable(), before);
  EXPECT_EQ(t.alice.match->length(), t.bob.match->length());
  EXPECT_EQ(t.alice.match->state(), t.bob.match->state());
  // The secret committed after the copy is gone: that seat can only give up.
  EXPECT_EQ(t.alice.match->due(), Due::Reveal);
  EXPECT_FALSE(t.alice.match->reveal());
  ASSERT_TRUE(t.alice.match->giveUp());
  t.both();
  EXPECT_EQ(*t.bob.match->outcome(), (Outcome{Outcome::Kind::GaveUp, {0}}));
}

TEST(Resume, WhatIsKeptStaysSmallWhateverTheMatchesLength) {
  Table t(std::make_shared<testing::CountToAHundred>());
  t.start();
  size_t largest = 0;
  for (int i = 0; i < 200 && !t.alice.match->outcome(); ++i) {
    Phone& p = t.alice.match->due() == Due::Play ? t.alice : t.bob;
    const uint8_t one = 1;
    ASSERT_TRUE(p.match->play(std::span(&one, 1)));
    t.both();
    largest = std::max({largest, t.alice.stored.size(), t.bob.stored.size()});
  }
  ASSERT_TRUE(t.alice.match->outcome());
  EXPECT_LT(largest, 512u); // a few hashes and one move in the outbox, never the match's length
  t.alice.die();
  t.resume(t.alice);
  t.both();
  EXPECT_EQ(t.alice.match->outcome(), t.bob.match->outcome());
}

TEST(Resume, KeptBytesThatAreNotThisMatchsAreRefusedWhole) {
  Table t(std::make_shared<HighCard>());
  t.start();
  const Bytes kept = t.alice.match->keep();
  ASSERT_TRUE(Match::resume(t.invitation, kept, t.rules, kAlice));
  Bytes cut(kept.begin(), kept.end() - 1), longer = kept, other = kept, version = kept;
  longer.push_back(0);
  other[1] ^= 1; // the match id
  version[0] = 2;
  for (const Bytes* b : {&cut, &longer, &other, &version})
    EXPECT_FALSE(Match::resume(t.invitation, *b, t.rules, kAlice));
  EXPECT_FALSE(Match::resume(t.invitation, Bytes{}, t.rules, kAlice));
}

} // namespace
} // namespace pp::play
