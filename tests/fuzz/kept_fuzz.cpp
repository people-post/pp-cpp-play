// The bytes a device keeps to go on (docs/KIT.md § What a product keeps), read back by `Match::resume`. They are this
// device's own, but stored outside the kit: a damaged or old store gives the decoder any bytes. Whatever they are,
// resume either refuses them whole or gives a match whose kept bytes, resumed again, keep the same; and so does a
// match so resumed after it is given the records of a match played past its start (a log of steps to read the kept
// entries against).
//
// The input's bytes 1 to 32 (the match id) are set to this match's, so the fuzzer reaches what follows them.

#include "play/Match.h"
#include "play/games/FourInARow.h"
#include "../people.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <utility>
#include <vector>

namespace {

using namespace pp::play;

struct Played {
  std::shared_ptr<const games::FourInARow> rules = std::make_shared<const games::FourInARow>();
  Match alice;
  Bytes invitation;
  std::vector<std::pair<PlayerId, Bytes>> records; // a match started and played six moves, with each sender
};

Played played() {
  auto rules = std::make_shared<const games::FourInARow>();
  testing::Counting random{1};
  auto invited = Match::invite(rules, {testing::kAlice, testing::kBob}, testing::kAlice, {},
                               testing::seedOf(testing::kAlice), random);
  if (!invited)
    std::abort();
  Played p{rules, std::move(*invited), {}, {}};
  p.invitation = p.alice.takeOutbox().front();
  auto bob = Match::open(p.invitation, testing::kAlice, rules, testing::kBob, testing::seedOf(testing::kBob));
  if (!bob || !bob->accept())
    std::abort();
  Match* devices[2] = {&p.alice, &*bob};
  const PlayerId people[2] = {testing::kAlice, testing::kBob};
  const auto deliver = [&] {
    for (bool more = true; more;) {
      more = false;
      for (int k = 0; k < 2; ++k)
        for (Bytes& b : devices[k]->takeOutbox()) {
          p.records.emplace_back(people[k], b);
          devices[1 - k]->receive(people[k], b);
          more = true;
        }
    }
  };
  deliver();
  for (int move = 0; move < 6; ++move) {
    for (int k = 0; k < 2; ++k) {
      if (devices[k]->due() != Due::Play)
        continue;
      const auto moves = rules->moves(devices[k]->state(), static_cast<Seat>(k));
      if (moves.empty() || !devices[k]->play(moves.front()))
        std::abort();
    }
    deliver();
  }
  return p;
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  static const Played p = played();
  const auto& rules = p.rules;
  const Bytes& invitation = p.invitation;
  const Match* invited = &p.alice;
  Bytes kept(data, data + size);
  if (kept.size() >= 33)
    std::copy(invited->id().bytes.begin(), invited->id().bytes.end(), kept.begin() + 1);
  for (const PlayerId& self : {testing::kAlice, testing::kBob}) {
    auto m = Match::resume(invitation, kept, rules, self, testing::seedOf(self));
    if (!m)
      continue;
    for (const bool given : {false, true}) {
      if (given)
        for (const auto& [from, record] : p.records)
          m->receive(from, record);
      const Bytes again = m->keep();
      auto n = Match::resume(invitation, again, rules, self, testing::seedOf(self));
      if (!n || n->keep() != again)
        std::abort();
    }
  }
  return 0;
}
