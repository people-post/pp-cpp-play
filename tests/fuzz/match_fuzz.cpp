// A match of four in a row between two devices (PL002, PL003, PL007), driven by the input, one byte a step:
//
//   0x00–0x7f   the first device acts on what is due: accepts, or plays column (byte % 8; 7 is refused)
//   0x80–0xef   the same for the second device
//   0xf0–0xf5   a device (even: the first) gives up, offers a draw, or accepts one
//   0xf6–0xff   the carrier: every record sent so far reaches the other device
//
// so moves cross, contend for an index and arrive late. At the end everything is delivered, and every record sent is
// handed to two fresh devices of the second player, in the order sent and in reverse. The log settles the same way
// whatever the order: the two fresh devices and both players' devices hold the same log length, state and outcome.

#include "play/Match.h"
#include "play/games/FourInARow.h"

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
    default:
      break;
  }
}

bool same(const Match& a, const Match& b) {
  return a.length() == b.length() && a.state() == b.state() && a.outcome() == b.outcome();
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  auto rules = std::make_shared<const games::FourInARow>();
  const PlayerId people[2] = {kAlice, kBob};
  Counting random[2] = {Counting{1}, Counting{100}};

  auto invited = Match::invite(rules, {kAlice, kBob}, kAlice, {}, random[0]);
  if (!invited)
    std::abort();
  std::optional<Match> devices[2];
  devices[0].emplace(std::move(*invited));
  const Bytes invitation = devices[0]->takeOutbox().front();
  auto opened = Match::open(invitation, kAlice, rules, kBob);
  if (!opened)
    std::abort();
  devices[1].emplace(std::move(*opened));

  std::vector<Sent> sent;
  size_t delivered = 0;
  auto collect = [&] {
    for (size_t d = 0; d < 2; ++d)
      for (Bytes& b : devices[d]->takeOutbox())
        sent.push_back({d, std::move(b)});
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
    } else {
      deliver();
    }
    collect();
  }
  deliver();

  if (!same(*devices[0], *devices[1]))
    std::abort();
  for (const bool reversed : {false, true}) {
    auto fresh = Match::open(invitation, kAlice, rules, kBob);
    if (!fresh)
      std::abort();
    for (size_t k = 0; k < sent.size(); ++k) {
      const Sent& s = sent[reversed ? sent.size() - 1 - k : k];
      (void)fresh->receive(people[s.from], s.record);
    }
    if (!same(*fresh, *devices[1]))
      std::abort();
  }
  return 0;
}
