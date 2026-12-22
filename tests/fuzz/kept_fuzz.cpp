// The bytes a device keeps to go on (docs/KIT.md § What a product keeps), read back by `Match::resume`. They are this
// device's own, but stored outside the kit: a damaged or old store gives the decoder any bytes. Whatever they are,
// resume either refuses them whole or gives a match whose kept bytes, resumed again, keep the same.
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

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  using namespace pp::play;
  auto rules = std::make_shared<const games::FourInARow>();
  testing::Counting random{1};
  auto invited = Match::invite(rules, {testing::kAlice, testing::kBob}, testing::kAlice, {},
                               testing::seedOf(testing::kAlice), random);
  if (!invited)
    std::abort();
  const Bytes invitation = invited->takeOutbox().front();
  Bytes kept(data, data + size);
  if (kept.size() >= 33)
    std::copy(invited->id().bytes.begin(), invited->id().bytes.end(), kept.begin() + 1);
  for (const PlayerId& self : {testing::kAlice, testing::kBob}) {
    auto m = Match::resume(invitation, kept, rules, self, testing::seedOf(self));
    if (!m)
      continue;
    const Bytes again = m->keep();
    auto n = Match::resume(invitation, again, rules, self, testing::seedOf(self));
    if (!n || n->keep() != again)
      std::abort();
  }
  return 0;
}
