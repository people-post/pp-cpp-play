// A device that restarts (docs/KIT.md § What a product keeps): the bytes a match keeps, stored before anything is
// sent, and the match opened again from them while the carrier's records come in again. They hold no secret: each is
// derived again from the person's seed (pp-specs PL010).

#include "fork.h"
#include "games.h"
#include "play/InMemory.h"
#include "play/games/FourInARow.h"
#include "play/Match.h"
#include "probe.h"
#include "table.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

namespace pp::play {
namespace {

using testing::Counting;
using testing::Fork;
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

  explicit Table(std::shared_ptr<const Rules> r, uint8_t nonce = 1) : rules(std::move(r)) {
    Counting random{nonce};
    auto m = Match::invite(rules, {kAlice, kBob}, kAlice, {}, testing::seedOf(kAlice), random);
    EXPECT_TRUE(m);
    alice.match.emplace(std::move(*m));
    alice.exchange();
    invitation = alice.carrier->kept(alice.match->id()).front().record;
    auto opened = Match::open(invitation, kAlice, rules, kBob, testing::seedOf(kBob));
    EXPECT_TRUE(opened);
    bob.match.emplace(std::move(*opened));
  }
  void resume(Phone& p, std::optional<Seed> seed = std::nullopt) {
    auto m = Match::resume(invitation, p.stored, rules, p.person, seed ? *seed : testing::seedOf(p.person));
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
    ASSERT_TRUE(bob.match->accept());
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
  ASSERT_TRUE(t.alice.match->commit(std::span(&kSeven, 1)));
  t.alice.exchange();
  t.alice.die();
  t.resume(t.alice);
  t.both();
  ASSERT_TRUE(t.bob.match->commit(std::span(&kThree, 1)));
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
  ASSERT_TRUE(t.bob.match->accept());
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
  ASSERT_TRUE(t.alice.match->commit(std::span(&kSeven, 1)));
  // What exchange does, cut short: stored, taken, and the device dies before the carrier has it.
  (void)t.alice.store(t.alice.match->keep());
  (void)t.alice.match->takeOutbox();
  t.alice.die();
  t.resume(t.alice);
  t.both();
  ASSERT_TRUE(t.bob.match->commit(std::span(&kThree, 1)));
  t.both();
  ASSERT_TRUE(t.alice.match->reveal());
  ASSERT_TRUE(t.bob.match->reveal());
  t.both();
  expectRoundPlayed(t);
}

TEST(Resume, AfterARoundThatMadeACommitmentAgainForALaterExchange) {
  // Alice's commit loses the exchange's first index to Bob's draw offer (a match is found where it does); her
  // exchange makes it again for the next index and sends it, and the device dies right after that round.
  for (uint8_t nonce = 1;; ++nonce) {
    ASSERT_LT(nonce, 64) << "no match found where the commit loses to the draw offer";
    Table t(std::make_shared<HighCard>(), nonce);
    t.start();
    ASSERT_TRUE(t.alice.match->commit(std::span(&kSeven, 1)));
    ASSERT_TRUE(t.bob.match->offerDraw());
    (void)t.alice.store(t.alice.match->keep());
    const Bytes commit = t.alice.match->takeOutbox().front();
    const Bytes offer = t.bob.match->takeOutbox().front();
    if (!(moveHashOf(offer) < moveHashOf(commit)))
      continue;
    (void)t.alice.carrier->send(t.alice.match->id(), commit);
    (void)t.bob.carrier->send(t.bob.match->id(), offer);
    const size_t before = t.onTable();
    t.alice.exchange(); // takes the offer, makes the commit again, stores, sends
    ASSERT_GT(t.onTable(), before);
    t.alice.die();
    t.resume(t.alice);
    t.both();
    ASSERT_TRUE(t.bob.match->commit(std::span(&kThree, 1)));
    t.both();
    ASSERT_TRUE(t.alice.match->reveal());
    ASSERT_TRUE(t.bob.match->reveal());
    t.both();
    expectRoundPlayed(t);
    return;
  }
}

TEST(Resume, ARevealThatLostItsIndexToADrawOfferIsMadeAgainWithoutTheChoice) {
  // Alice reveals first; Bob, not having seen it, offers a draw at the same index. The step of reveals is not complete
  // (Bob has not revealed), so the offer, a step of one, stands there. Alice's reveal is made again from its own
  // record, on a live device whose sealed choices are forgotten and on one resumed from what it stored; Bob's reveal
  // then completes the step, which declines the offer.
  for (const bool resumed : {false, true}) {
    Table t(std::make_shared<HighCard>());
    t.start();
    ASSERT_TRUE(t.alice.match->commit(std::span(&kSeven, 1)));
    ASSERT_TRUE(t.bob.match->commit(std::span(&kThree, 1)));
    t.both();
    ASSERT_TRUE(t.alice.match->reveal());
    ASSERT_TRUE(t.bob.match->offerDraw());
    const Bytes offer = t.bob.match->takeOutbox().front();
    (void)t.alice.store(t.alice.match->keep());
    const Bytes reveal = t.alice.match->takeOutbox().front();
    (void)t.alice.carrier->send(t.alice.match->id(), reveal);
    (void)t.bob.carrier->send(t.bob.match->id(), offer);
    if (resumed) {
      t.alice.die();
      t.resume(t.alice);
    }
    MatchProbe::forgetChoices(*t.alice.match);
    t.both();
    EXPECT_TRUE(t.alice.match->drawOffer()) << (resumed ? "resumed" : "live");
    ASSERT_EQ(t.bob.match->due(), Due::Reveal);
    ASSERT_TRUE(t.bob.match->reveal());
    t.both();
    expectRoundPlayed(t);
    EXPECT_FALSE(t.alice.match->drawOffer());
  }
}

TEST(Resume, APersonsDevicesMakeOneRecordForChanceAndKeepNothingForIt) {
  // Both of Alice's devices commit and reveal in every one of a hundred chance exchanges, as a product may do by
  // itself: they make the same records, so the log never forks, and neither keeps anything for chance. What they
  // keep always resumes.
  auto rules = std::make_shared<testing::ChanceRounds>();
  InMemoryTable table;
  Counting random{1};
  auto invited = Match::invite(rules, {kAlice, kBob}, kAlice, {}, testing::seedOf(kAlice), random);
  ASSERT_TRUE(invited);
  std::vector<Phone> phones;
  phones.push_back(Phone{kAlice, table.carrierFor(kAlice), std::move(*invited), {}});
  phones[0].exchange();
  const Bytes invitation = phones[0].carrier->kept(phones[0].match->id()).front().record;
  for (const PlayerId& person : {kAlice, kBob}) {
    auto opened = Match::open(invitation, kAlice, rules, person, testing::seedOf(person));
    ASSERT_TRUE(opened);
    phones.push_back(Phone{person, table.carrierFor(person), std::move(*opened), {}});
  }
  ASSERT_TRUE(phones[2].match->accept());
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
        ASSERT_TRUE(p.match->commit({})) << p.person.value << " in round " << i;
      }
    }
    round();
    for (Phone& p : phones) {
      if (p.match->due() == Due::Reveal) {
        ASSERT_TRUE(p.match->reveal()) << p.person.value << " in round " << i;
      }
    }
    round();
    for (Phone& p : phones) {
      largest = std::max(largest, p.stored.size());
      EXPECT_EQ(MatchProbe::sealedChoices(*p.match), 0u);
      ASSERT_TRUE(Match::resume(invitation, p.match->keep(), rules, p.person, testing::seedOf(p.person)))
          << "round " << i;
    }
  }
  ASSERT_TRUE(phones[2].match->outcome());
  for (const Phone& p : phones)
    EXPECT_EQ(p.match->state(), Bytes{100}) << p.person.value;
  // The table never holds two different moves of one seat at one index: Alice's devices made the same records. (It
  // holds moves that lost their index to the other seat's, made again at the next, as when two people move at once.)
  std::map<std::pair<uint64_t, Seat>, std::set<MoveHash>> moves;
  for (const Carried& c : table.carrierFor(kBob)->kept(phones[0].match->id())) {
    const auto r = decode(c.record);
    if (const auto* m = std::get_if<Move>(&*r))
      moves[{m->index, m->seat}].insert(moveHashOf(c.record));
  }
  ASSERT_FALSE(moves.empty());
  for (const auto& [at, hashes] : moves)
    EXPECT_EQ(hashes.size(), 1u) << "index " << at.first << " seat " << int(at.second);
  // A few move hashes (own moves at the log's latest index and in the step open above it), the outbox, and where the
  // device revealed while its reveal is in the outbox.
  EXPECT_LT(largest, 448u);
}

TEST(Resume, ACommitRightAfterResumeBesideOneStillInTheOutboxCanBeRevealedWhicheverStands) {
  // Misuse: after resuming, the product lets the player commit before exchanging, while the commitment made before
  // the restart is still in the outbox. Both reach the same index; whichever stands, this device keeps its choice.
  const uint8_t two = 2;
  std::set<std::pair<uint8_t, uint8_t>> outcomes; // the points after the round
  for (uint8_t nonce = 1; nonce <= 12; ++nonce) {
    Table t(std::make_shared<HighCard>(), nonce);
    t.start();
    ASSERT_TRUE(t.alice.match->commit(std::span(&kSeven, 1)));
    (void)t.alice.store(t.alice.match->keep());
    (void)t.alice.match->takeOutbox(); // died before sending
    t.alice.die();
    t.resume(t.alice);
    for (const Carried& c : t.alice.carrier->kept(t.alice.match->id())) // records in, nothing sent yet
      (void)t.alice.match->receive(c.from, c.record);
    // PL016: the device committed for this step before the restart, so a second commitment is refused (it would
    // be a double); exchanging first, the product finds it.
    EXPECT_FALSE(t.alice.match->commit(std::span(&two, 1)));
    t.both();
    ASSERT_TRUE(t.bob.match->commit(std::span(&kThree, 1)));
    t.both();
    ASSERT_TRUE(t.alice.match->reveal()) << "nonce " << int(nonce);
    ASSERT_TRUE(t.bob.match->reveal());
    t.both();
    EXPECT_EQ(t.alice.match->state(), t.bob.match->state());
    outcomes.insert({t.alice.match->state()[2], t.alice.match->state()[3]});
  }
  EXPECT_EQ(outcomes, (std::set<std::pair<uint8_t, uint8_t>>{{1, 0}})) << "the commitment made before the restart";
}

TEST(Resume, AStoreThatFailsSendsNothingAndTheNextExchangeSendsTheSame) {
  Table t(std::make_shared<HighCard>());
  t.start();
  ASSERT_TRUE(t.alice.match->commit(std::span(&kSeven, 1)));
  const size_t before = t.onTable();
  const auto failed = exchange(*t.alice.match, *t.alice.carrier, [](std::span<const uint8_t>) { return false; });
  EXPECT_FALSE(failed);
  EXPECT_EQ(t.onTable(), before);
  EXPECT_TRUE(t.alice.match->hasOutbox());
  t.alice.exchange();
  EXPECT_EQ(t.onTable(), before + 1);
  EXPECT_FALSE(t.alice.match->hasOutbox());
}

TEST(Resume, TwoDevicesOfAPersonSealingDifferentChoicesEndTheMatchAsItsGiveUp) {
  // PL016: Alice's two devices commit different choices for one step, honestly, and Bob commits once. Two different
  // commitments of one seat for one step are a double: the match ends as Alice's give-up, in either order of arrival
  // and through a resume in between. The cost of the rule to an honest person; a product seals on one device at a time.
  const uint8_t two = 2;
  for (const bool otherFirst : {true, false}) {
    Fork f(std::make_shared<HighCard>());
    ASSERT_TRUE(f.a1->commit(std::span(&kSeven, 1)));
    ASSERT_TRUE(f.a2->commit(std::span(&two, 1)));
    const size_t c1 = f.take(*f.a1, kAlice), c2 = f.take(*f.a2, kAlice);
    ASSERT_TRUE(f.b1->commit(std::span(&kThree, 1)));
    const size_t bob = f.take(*f.b1, kBob);
    if (otherFirst)
      f.giveOne(*f.a1, c2);
    f.giveOne(*f.a1, bob);
    auto again = Match::resume(f.invitation, f.a1->keep(), f.rules, kAlice, testing::seedOf(kAlice));
    ASSERT_TRUE(again);
    *f.a1 = std::move(*again);
    (void)c1;
    for (Match* m : f.all())
      f.give(*m, 0);
    for (Match* m : f.all()) {
      EXPECT_EQ(m->outcome(), (Outcome{Outcome::Kind::GaveUp, {0}}));
      EXPECT_TRUE(MatchProbe::settlesAsFromZero(*m));
    }
  }
}

TEST(Resume, ALateSecondBuildOnTheLowerOfTwoMovesNoLongerRewindsTheLog) {
  // What pp-specs PL011 closed (docs/KIT.md § When a move is final). Alice's two devices play different columns at one
  // index; Bob builds on the higher-hash one and seven more moves follow on it. Then a move of Bob's other device,
  // built on the lower-hash one while it was offline, arrives: that branch has one change of seat, the other eight, and
  // the log stays where it was.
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
  const Bytes state = high.state();
  // Bob's offline device comes back with its move on X; a fresh device gets everything.
  for (Match* m : {&high, &*f.b1}) {
    f.giveOne(*m, x);
    f.giveOne(*m, onX);
  }
  auto fresh = Match::open(f.invitation, kAlice, f.rules, kBob, testing::seedOf(kBob));
  ASSERT_TRUE(fresh);
  f.give(*fresh, 0);
  for (Match* m : {&high, &*f.b1, &*fresh}) {
    EXPECT_EQ(m->length(), k + 8);
    EXPECT_EQ(m->state(), state);
    EXPECT_TRUE(MatchProbe::settlesAsFromZero(*m));
  }
}

TEST(Resume, AKeptRevealEntryOfAnyIndexIsReadWithinTheLog) {
  // Kept bytes come from a store outside the kit, so the index an entry of where the device revealed names may be any
  // value, the largest included. Given a log of steps, the device reads it without going past the log's end: the entry
  // does not match the log, so it is kept, and the kept bytes resume to the same.
  Fork f(std::make_shared<HighCard>());
  const uint8_t two = 2, three = 3;
  ASSERT_TRUE(f.a1->commit(std::span(&two, 1)));
  f.take(*f.a1, kAlice);
  f.give(*f.b1, 0);
  ASSERT_TRUE(f.b1->commit(std::span(&three, 1)));
  f.take(*f.b1, kBob);
  f.give(*f.a1, 0);
  const Bytes kept = f.a1->keep();
  ASSERT_GE(kept.size(), 8u);
  ASSERT_TRUE(std::all_of(kept.end() - 8, kept.end(), [](uint8_t b) { return b == 0; })) << "no entries yet";
  for (const uint64_t begun : {~uint64_t{0}, ~uint64_t{0} - 1, uint64_t{1}, uint64_t{2}, uint64_t{1000}}) {
    // The last field is the entries' count (u64, big-endian), then each entry: u64 index, 32 before, 32 step.
    Bytes patched(kept.begin(), kept.end() - 8);
    const Bytes entry = [&] {
      Bytes e{0, 0, 0, 0, 0, 0, 0, 1};
      for (int k = 7; k >= 0; --k)
        e.push_back(static_cast<uint8_t>(begun >> (8 * k)));
      e.insert(e.end(), 32, 0x11);
      e.insert(e.end(), 32, 0x22);
      return e;
    }();
    patched.insert(patched.end(), entry.begin(), entry.end());
    auto r = Match::resume(f.invitation, patched, f.rules, kAlice, testing::seedOf(kAlice));
    ASSERT_TRUE(r) << r.error().message;
    f.give(*r, 0);
    const Bytes again = r->keep();
    EXPECT_TRUE(std::equal(entry.begin() + 8, entry.end(), again.end() - 72)) << "kept: " << begun;
    auto s = Match::resume(f.invitation, again, f.rules, kAlice, testing::seedOf(kAlice));
    ASSERT_TRUE(s);
    EXPECT_EQ(s->keep(), again);
  }
}

TEST(Resume, FromAnOlderCopyLosesOnlyWhatCameAfterIt) {
  // A chance exchange loses nothing: its secrets are derived again. A sealed choice made after the copy is gone: the
  // device cannot tell its commit from another device's, so it waits, and the person can only give up.
  for (const bool sealed : {false, true}) {
    Table t(sealed ? std::shared_ptr<const Rules>(std::make_shared<HighCard>())
                   : std::make_shared<testing::HighRoll>());
    t.start();
    const Bytes older = t.alice.match->keep();
    const auto choice = sealed ? std::span(&kSeven, 1) : std::span<const uint8_t>{};
    ASSERT_TRUE(t.alice.match->commit(choice));
    ASSERT_TRUE(t.bob.match->commit(sealed ? std::span(&kThree, 1) : std::span<const uint8_t>{}));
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
    if (!sealed) {
      ASSERT_EQ(t.alice.match->due(), Due::Reveal);
      ASSERT_TRUE(t.alice.match->reveal());
      ASSERT_TRUE(t.bob.match->reveal());
      t.both();
      EXPECT_TRUE(t.bob.match->outcome());
      EXPECT_EQ(t.alice.match->outcome(), t.bob.match->outcome());
      continue;
    }
    EXPECT_EQ(t.alice.match->due(), Due::Nothing);
    EXPECT_FALSE(t.alice.match->reveal());
    ASSERT_TRUE(t.alice.match->giveUp());
    t.both();
    EXPECT_EQ(*t.bob.match->outcome(), (Outcome{Outcome::Kind::GaveUp, {0}}));
  }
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

TEST(Resume, ASealedChoiceIsFinishedWithWhicheverSeatCommitsFirst) {
  // Eighty rounds of high card with equal cards, so the match goes on: each seat's choice is finished with once its
  // exchange has ended, whether it committed first or second, so every commit is accepted and what is kept stays
  // small. (A choice recorded under the exchange's first index rather than its commit's was never finished for the
  // seat that commits second, which was refused at the 65th round.)
  for (const bool bobFirst : {false, true}) {
    Table t(std::make_shared<HighCard>());
    t.start();
    size_t largest = 0;
    for (int round = 0; round < 80; ++round) {
      Phone& first = bobFirst ? t.bob : t.alice;
      Phone& second = bobFirst ? t.alice : t.bob;
      ASSERT_TRUE(first.match->commit(std::span(&kSeven, 1))) << "round " << round;
      t.both();
      ASSERT_TRUE(second.match->commit(std::span(&kSeven, 1))) << "round " << round;
      t.both();
      for (Phone* p : {&first, &second}) {
        ASSERT_EQ(p->match->due(), Due::Reveal) << "round " << round;
        ASSERT_TRUE(p->match->reveal());
        t.both();
      }
      for (Phone* p : {&t.alice, &t.bob}) {
        // A choice is finished with once a step after its reveal holds another seat's move: the next round's step of
        // commitments, so one round's choice is kept beside the next one's until that step is complete.
        EXPECT_LE(MatchProbe::sealedChoices(*p->match), 2u) << p->person.value << " in round " << round;
        largest = std::max(largest, p->match->keep().size());
      }
    }
    EXPECT_FALSE(t.alice.match->outcome());
    EXPECT_LT(largest, 512u) << (bobFirst ? "Bob" : "Alice") << " committing first";
  }
}

TEST(Resume, KeptBytesThatAreNotThisMatchsAreRefusedWhole) {
  Table t(std::make_shared<HighCard>());
  t.start();
  ASSERT_TRUE(t.alice.match->commit(std::span(&kSeven, 1)));
  const Bytes kept = t.alice.match->keep();
  ASSERT_TRUE(Match::resume(t.invitation, kept, t.rules, kAlice, testing::seedOf(kAlice)));
  Bytes cut(kept.begin(), kept.end() - 1), longer = kept, other = kept, older = kept, newer = kept;
  longer.push_back(0);
  other[1] ^= 1; // the match id
  older[0] = 1;  // the version before secrets were derived
  newer[0] = 5;
  Bytes beforeSteps(kept.begin(), kept.end() - 8); // version 2 had no reveals kept
  beforeSteps[0] = 2;
  Bytes beforeLists = kept; // version 3, kept by 0.6.0: a match whose reveals list nothing does not go on
  beforeLists[0] = 3;
  for (const Bytes* b : {&cut, &longer, &other, &older, &newer, &beforeSteps, &beforeLists})
    EXPECT_FALSE(Match::resume(t.invitation, *b, t.rules, kAlice, testing::seedOf(kAlice)));
  EXPECT_FALSE(Match::resume(t.invitation, Bytes{}, t.rules, kAlice, testing::seedOf(kAlice)));
}

} // namespace
} // namespace pp::play
