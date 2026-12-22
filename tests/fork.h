#pragma once

// Four devices at one match, records handed by hand: Alice's two and Bob's two, each person's devices with that
// person's seed.

#include "play/Match.h"
#include "table.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace pp::play::testing {

struct Fork {
  std::shared_ptr<const Rules> rules;
  std::vector<std::pair<PlayerId, Bytes>> sent; // every record, with its sender
  Bytes invitation;
  std::optional<Match> a1, a2, b1, b2;

  explicit Fork(std::shared_ptr<const Rules> r, uint8_t nonce = 1) : rules(std::move(r)) {
    Counting random{nonce};
    a1.emplace(std::move(*Match::invite(rules, {kAlice, kBob}, kAlice, {}, seedOf(kAlice), random)));
    invitation = a1->takeOutbox().front();
    a2.emplace(std::move(*Match::open(invitation, kAlice, rules, kAlice, seedOf(kAlice))));
    b1.emplace(std::move(*Match::open(invitation, kAlice, rules, kBob, seedOf(kBob))));
    b2.emplace(std::move(*Match::open(invitation, kAlice, rules, kBob, seedOf(kBob))));
    EXPECT_TRUE(b1->accept());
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

} // namespace pp::play::testing
