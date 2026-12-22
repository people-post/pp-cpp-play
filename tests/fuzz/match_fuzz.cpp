// A match between three devices, two of Alice's and one of Bob's (PL002, PL003, PL007, PL010, PL011), of four in a
// row or of chance rounds as the first byte says (even, odd), driven by the rest of the input, one byte a step:
//
//   0x00–0x4f   Alice's first device acts on what is due: accepts, plays column (byte % 8; 7 is refused), commits or
//               reveals
//   0x50–0x9f   the same for Alice's second device
//   0xa0–0xef   the same for Bob's device
//   0xf0–0xf5   a device (byte % 3) gives up, offers a draw, or accepts one (by byte, in turn)
//   0xf6–0xf8   the carrier: every record sent so far reaches device byte − 0xf6
//   0xf9–0xfb   the carrier: every record sent so far reaches every device
//   0xfc–0xfe   device byte − 0xfc dies and is opened again from what its product kept
//   0xff        nothing
//
// so moves cross, a person's two devices move at one index, a device builds on one of two moves it saw alone, records
// arrive late, and devices restart. At the end everything is delivered, and every record sent is handed to two fresh
// devices of Bob's, in the order sent and in reverse (again while the log grows, as a carrier gives again what a
// match refused for being too far ahead of its log). The log settles the same way whatever the order: the fresh
// devices and every player's device hold the same log length, state and outcome, and each holds what settling from
// index 0 gives (it settled from the index a record changed). Where one seat made more moves at one index than a
// match holds, which a device holds depends on their order, so only each device's own settling is checked.

#include "play/Match.h"
#include "play/Record.h"
#include "play/games/FourInARow.h"
#include "../games.h"
#include "../probe.h"
#include "../people.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace {

using namespace pp::play;

using testing::kAlice;
using testing::kBob;
using testing::seedOf;

constexpr size_t kDevices = 3;

// A record the match stored (Taken, Kept, Held, OutOfStep): what makes exchange() go round again.
bool isNew(Receipt r) {
  return r == Receipt::Taken || r == Receipt::Kept || r == Receipt::Held || r == Receipt::OutOfStep;
}

struct Sent {
  size_t from; // device index
  Bytes record;
};

void act(Match& m, uint8_t byte) {
  switch (m.due()) {
    case Due::Accept:
      (void)m.accept();
      break;
    case Due::Play: {
      const uint8_t column = byte % 8;
      (void)m.play(std::span(&column, 1));
      break;
    }
    case Due::Commit:
      (void)m.commit({});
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
  const PlayerId people[kDevices] = {kAlice, kAlice, kBob};
  testing::Counting random{1};

  auto invited = Match::invite(rules, {kAlice, kBob}, kAlice, {}, seedOf(kAlice), random);
  if (!invited)
    std::abort();
  std::optional<Match> devices[kDevices];
  Bytes stored[kDevices]; // what each device's product keeps (docs/KIT.md § What a product keeps)
  devices[0].emplace(std::move(*invited));
  stored[0] = devices[0]->keep();
  const Bytes invitation = devices[0]->takeOutbox().front();
  for (size_t d = 1; d < kDevices; ++d) {
    auto opened = Match::open(invitation, kAlice, rules, people[d], seedOf(people[d]));
    if (!opened)
      std::abort();
    devices[d].emplace(std::move(*opened));
  }

  std::vector<Sent> sent;
  size_t delivered[kDevices] = {}; // each device has received every record before this one, but its own
  auto collect = [&] {
    for (size_t d = 0; d < kDevices; ++d) {
      if (devices[d]->hasOutbox()) {
        stored[d] = devices[d]->keep(); // kept before sent; never what resume refuses
        if (!Match::resume(invitation, stored[d], rules, people[d], seedOf(people[d])))
          std::abort();
      }
      for (Bytes& b : devices[d]->takeOutbox())
        sent.push_back({d, std::move(b)});
    }
  };
  // A device dies and its product opens it again from what it kept (or afresh, having kept nothing); the carrier
  // then gives it back what it had: its own records and the others' it had received.
  auto restart = [&](size_t d) {
    auto again = stored[d].empty() ? Match::open(invitation, kAlice, rules, people[d], seedOf(people[d]))
                                   : Match::resume(invitation, stored[d], rules, people[d], seedOf(people[d]));
    if (!again)
      std::abort();
    devices[d].emplace(std::move(*again));
    for (size_t k = 0; k < sent.size(); ++k)
      if (sent[k].from == d || k < delivered[d])
        (void)devices[d]->receive(people[sent[k].from], sent[k].record);
  };
  auto deliverTo = [&](size_t d) {
    for (; delivered[d] < sent.size(); ++delivered[d])
      if (sent[delivered[d]].from != d)
        devices[d]->receive(people[sent[delivered[d]].from], sent[delivered[d]].record);
  };
  auto deliver = [&] {
    for (bool more = true; more;) {
      collect();
      more = false;
      for (size_t d = 0; d < kDevices; ++d) {
        more = more || delivered[d] < sent.size();
        deliverTo(d);
      }
    }
  };

  for (size_t i = 0; i < size; ++i) {
    const uint8_t byte = data[i];
    if (byte < 0xf0) {
      act(*devices[byte / 0x50], byte);
    } else if (byte < 0xf6) {
      Match& m = *devices[byte % 3];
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
    } else if (byte < 0xf9) {
      collect();
      deliverTo(byte - 0xf6);
    } else if (byte < 0xfc) {
      deliver();
    } else if (byte < 0xff) {
      restart(byte - 0xfc);
    }
    collect();
  }
  deliver();
  // As exchange() does: every device is given every record again until a pass brings nothing new and sends nothing (a
  // move refused for now, too far past the log, is held once the log has grown; a device may make an own move again).
  // A pass that brings something new stores a record on a device that did not hold it, so there are at most as many
  // as devices times records.
  for (size_t pass = 0;; ++pass) {
    if (pass > kDevices * sent.size())
      std::abort();
    const size_t before = sent.size();
    bool fresh = false;
    for (size_t d = 0; d < kDevices; ++d)
      for (const Sent& s : sent)
        fresh = isNew(devices[d]->receive(people[s.from], s.record)) || fresh;
    collect();
    if (!fresh && sent.size() == before)
      break;
    deliver();
  }

  // Each settled from the index a record changed; settling from index 0 gives the same.
  for (auto& d : devices)
    if (!MatchProbe::settlesAsFromZero(*d))
      std::abort();
  // A seat with more than kHeldPerSeat different moves at one index is past what a match holds: which it holds
  // depends on the order they came in, and devices may settle differently from there (docs/FORMAT.md § Limits). A
  // person acting on two devices out of touch with each other can get there across forks; the devices need not agree.
  std::map<std::pair<uint64_t, Seat>, std::set<MoveHash>> made;
  for (const Sent& s : sent) {
    const auto record = decode(s.record);
    if (record && std::holds_alternative<Move>(*record)) {
      const Move& m = std::get<Move>(*record);
      made[{m.index, m.seat}].insert(moveHashOf(s.record));
    }
  }
  for (const auto& [at, hashes] : made)
    if (hashes.size() > limit::kHeldPerSeat)
      return 0;

  for (size_t d = 1; d < kDevices; ++d)
    if (!same(*devices[0], *devices[d]))
      std::abort();
  for (const bool reversed : {false, true}) {
    auto fresh = Match::open(invitation, kAlice, rules, kBob, seedOf(kBob));
    if (!fresh)
      std::abort();
    // Passes over every record until one brings nothing new, as exchange() does (in reverse, a log past kAheadOfLog
    // is held only after a pass).
    for (bool more = true; more;) {
      more = false;
      for (size_t k = 0; k < sent.size(); ++k) {
        const Sent& s = sent[reversed ? sent.size() - 1 - k : k];
        more = isNew(fresh->receive(people[s.from], s.record)) || more;
      }
    }
    if (!same(*fresh, *devices[2]) || !MatchProbe::settlesAsFromZero(*fresh))
      std::abort();
  }
  return 0;
}
