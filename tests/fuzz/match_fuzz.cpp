// A match between two devices (PL002, PL003, PL007), of four in a row or of chance rounds as the first byte says
// (even, odd), driven by the rest of the input, one byte a step:
//
//   0x00–0x7f   the first device acts on what is due: accepts, plays column (byte % 8; 7 is refused), commits or
//               reveals
//   0x80–0xef   the same for the second device
//   0xf0–0xf5   a device (even: the first) gives up, offers a draw, or accepts one
//   0xf6–0xfb   the carrier: every record sent so far reaches the other device
//   0xfc–0xff   a device (even: the first) dies and is opened again from what its product kept
//
// so moves cross, contend for an index and arrive late, and devices restart. At the end everything is delivered, and
// every record sent is handed to two fresh devices of the second player, in the order sent and in reverse. The log
// settles the same way whatever the order: the two fresh devices and both players' devices hold the same log length,
// state and outcome, and each holds what settling from index 0 gives (it settled from the index a record changed).

#include "play/Match.h"
#include "play/games/FourInARow.h"
#include "../games.h"
#include "../probe.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace {

using namespace pp::play;

class Counting final : public RandomSource {
public:
  explicit Counting(uint8_t first) : next_(first) {}
  void fill(std::span<uint8_t> out) override {
    for (uint8_t& b : out)
      b = next_++;
  }

private:
  uint8_t next_;
};

const PlayerId kAlice{"alice"}, kBob{"bob"};

struct Sent {
  size_t from; // device index
  Bytes record;
};

void act(Match& m, uint8_t byte, RandomSource& random) {
  switch (m.due()) {
    case Due::Accept:
      (void)m.accept(random);
      break;
    case Due::Play: {
      const uint8_t column = byte % 8;
      (void)m.play(std::span(&column, 1));
      break;
    }
    case Due::Commit:
      (void)m.commit({}, random);
      break;
    case Due::Reveal:
      (void)m.reveal();
      break;
    default:
      break;
  }
}

bool same(const Match& a, const Match& b) {
  return a.length() == b.length() && a.state() == b.state() && a.outcome() == b.outcome();
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  // The first byte picks the game: four in a row (open turns), or chance rounds (commit and reveal every round).
  if (size == 0)
    return 0;
  std::shared_ptr<const Rules> rules;
  if (data[0] % 2 == 0)
    rules = std::make_shared<const games::FourInARow>();
  else
    rules = std::make_shared<const testing::ChanceRounds>();
  ++data;
  --size;
  const PlayerId people[2] = {kAlice, kBob};
  Counting random[2] = {Counting{1}, Counting{100}};

  auto invited = Match::invite(rules, {kAlice, kBob}, kAlice, {}, random[0]);
  if (!invited)
    std::abort();
  std::optional<Match> devices[2];
  Bytes stored[2]; // what each device's product keeps (docs/KIT.md § What a product keeps)
  devices[0].emplace(std::move(*invited));
  stored[0] = devices[0]->keep();
  const Bytes invitation = devices[0]->takeOutbox().front();
  auto opened = Match::open(invitation, kAlice, rules, kBob);
  if (!opened)
    std::abort();
  devices[1].emplace(std::move(*opened));

  std::vector<Sent> sent;
  size_t delivered = 0;
  auto collect = [&] {
    for (size_t d = 0; d < 2; ++d) {
      if (devices[d]->hasOutbox()) {
        stored[d] = devices[d]->keep(); // kept before sent; never what resume refuses
        if (!Match::resume(invitation, stored[d], rules, people[d]))
          std::abort();
      }
      for (Bytes& b : devices[d]->takeOutbox())
        sent.push_back({d, std::move(b)});
    }
  };
  // A device dies and its product opens it again from what it kept (or afresh, having kept nothing); the carrier
  // then gives it back what it had: its own records and the others' it had received.
  auto restart = [&](size_t d) {
    auto again = stored[d].empty() ? Match::open(invitation, kAlice, rules, people[d])
                                   : Match::resume(invitation, stored[d], rules, people[d]);
    if (!again)
      std::abort();
    devices[d].emplace(std::move(*again));
    for (size_t k = 0; k < sent.size(); ++k)
      if (sent[k].from == d || k < delivered)
        (void)devices[d]->receive(people[sent[k].from], sent[k].record);
  };
  auto deliver = [&] {
    for (bool more = true; more;) {
      collect();
      more = delivered < sent.size();
      for (; delivered < sent.size(); ++delivered)
        devices[1 - sent[delivered].from]->receive(people[sent[delivered].from], sent[delivered].record);
    }
  };

  for (size_t i = 0; i < size; ++i) {
    const uint8_t byte = data[i];
    if (byte < 0xf0) {
      const size_t d = byte < 0x80 ? 0 : 1;
      act(*devices[d], byte, random[d]);
    } else if (byte < 0xf6) {
      Match& m = *devices[byte % 2];
      switch ((byte - 0xf0) / 2) {
        case 0:
          (void)m.giveUp();
          break;
        case 1:
          (void)m.offerDraw();
          break;
        default:
          (void)m.acceptDraw();
          break;
      }
    } else if (byte < 0xfc) {
      deliver();
    } else {
      restart(byte % 2);
    }
    collect();
  }
  deliver();

  if (!same(*devices[0], *devices[1]))
    std::abort();
  // Each settled from the index a record changed; settling from index 0 gives the same.
  for (auto& d : devices)
    if (!MatchProbe::settlesAsFromZero(*d))
      std::abort();
  for (const bool reversed : {false, true}) {
    auto fresh = Match::open(invitation, kAlice, rules, kBob);
    if (!fresh)
      std::abort();
    for (size_t k = 0; k < sent.size(); ++k) {
      const Sent& s = sent[reversed ? sent.size() - 1 - k : k];
      (void)fresh->receive(people[s.from], s.record);
    }
    if (!same(*fresh, *devices[1]) || !MatchProbe::settlesAsFromZero(*fresh))
      std::abort();
  }
  return 0;
}
