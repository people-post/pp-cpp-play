// A match of three seats with turns of one seat (and sealed rounds), endings, gives-up and draw offers, between five
// devices: two of seat 0's person, one of seat 1's, two of seat 2's (pp-specs PL014, PL016, PL018). The first byte picks
// the game: the ring (even) or the ring with a sealed round every fourth step (odd). Then one byte a step:
//
//   0x00–0x9f   device byte / 0x20 acts on what is due: accepts, or plays 1 to 3 (byte % 3 + 1)
//   0xa0–0xb3   device (byte − 0xa0) % 5 gives up, offers a draw, accepts one, or ends (by (byte − 0xa0) / 5)
//   0xb4–0xb8   the carrier: every record sent so far reaches device byte − 0xb4
//   0xb9–0xc7   the carrier: the records of one seat ((byte − 0xb9) / 5) reach one device ((byte − 0xb9) % 5)
//   0xc8–0xcc   the carrier: every record sent so far reaches every device
//   0xcd–0xd1   device byte − 0xcd dies and is opened again from what its product kept
//   0xd2–0xd6   a seat's person (seat byte − 0xd2, then i and i + 1, modulo 3), not following the kit, sends a second
//               commitment for the step its latest commitment is in, and a reveal that opens it, naming the step of
//               commitments another seat's latest reveal names; at 0xd5 and 0xd6 also a reveal that opens nothing,
//               naming the step of the second commitment and the others' lowest
//   else        nothing
//
// Checked: PL014's sentence on every device at every record it takes: once an ending of end moves stands, records of
// one seat alone leave the match with no outcome only onto a log on which every seat has a move from where it leaves
// the old one (PL018: an ended step gives way only to a branch every seat played on). At the end, every device given
// every record again until a pass brings nothing new, the devices agree, two fresh devices given the records in order
// and in reverse agree with them, and each settles as from index 0. And the reveals sent not following the kit take
// away no step of commitments a reveal of the kit names, unless two seats or more have several commitments their own
// reveals open there (pp-specs PL018: then none of them is formed but the lowest).
//
// MATCH3_STATS=1 in the environment prints counts at exit; MATCH3_TRACE=1 traces every record.

#include "play/Hash.h"
#include "play/Match.h"
#include "play/Record.h"
#include "../people.h"
#include "../probe.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <variant>
#include <vector>

namespace pp::play {
namespace {

// Three seats in a ring; each in turn adds 1 to 3 to a count. The seat that brings it to 30 or more wins.
class Ring final : public Rules {
public:
  std::string_view game() const override { return "ring"; }
  uint32_t version() const override { return 1; }
  size_t maxStateBytes() const override { return 2; }
  Roe<Bytes> start(size_t players, std::span<const uint8_t>, const Digest& chance) const override {
    if (players != 3)
      return Error("three players");
    return Bytes{0, static_cast<uint8_t>(chance[0] % 3)};
  }
  Turn turn(std::span<const uint8_t> s) const override { return Turn{TurnKind::Open, {s[1]}}; }
  Roe<Bytes> play(std::span<const uint8_t> s, Seat seat, std::span<const uint8_t> move) const override {
    if (seat != s[1] || move.size() != 1 || move[0] < 1 || move[0] > 3 || s[0] >= 30)
      return Error("not allowed");
    return Bytes{static_cast<uint8_t>(s[0] + move[0]), static_cast<uint8_t>((seat + 1) % 3)};
  }
  std::optional<Outcome> outcome(std::span<const uint8_t> s) const override {
    if (s[0] < 30)
      return std::nullopt;
    return Outcome{Outcome::Kind::Won, {static_cast<Seat>((s[1] + 2) % 3)}};
  }
};

// The same ring, but every fourth step is a sealed round of all three seats (each picks 1 to 3, added to a sum), so
// two devices of one person can commit two different choices: a double (PL016).
// state: count, next seat, seats that played in the round (bits), sum
class SealedRing final : public Rules {
public:
  std::string_view game() const override { return "sealed-ring"; }
  uint32_t version() const override { return 1; }
  size_t maxStateBytes() const override { return 4; }
  Roe<Bytes> start(size_t players, std::span<const uint8_t>, const Digest& chance) const override {
    if (players != 3)
      return Error("three players");
    return Bytes{0, static_cast<uint8_t>(chance[0] % 3), 0, 0};
  }
  Turn turn(std::span<const uint8_t> s) const override {
    if (s[0] >= 30)
      return {};
    if (s[0] % 4 == 3)
      return Turn{TurnKind::Sealed, {0, 1, 2}};
    return Turn{TurnKind::Open, {s[1]}};
  }
  Roe<Bytes> play(std::span<const uint8_t> s, Seat seat, std::span<const uint8_t> move) const override {
    if (s[0] >= 30 || move.size() != 1 || move[0] < 1 || move[0] > 3)
      return Error("not allowed");
    Bytes next(s.begin(), s.end());
    if (s[0] % 4 == 3) {
      if (seat > 2 || (s[2] >> seat) & 1)
        return Error("not allowed");
      next[2] = static_cast<uint8_t>(next[2] | (1u << seat));
      next[3] = static_cast<uint8_t>(next[3] + move[0]);
      if (next[2] == 7) {
        next[0] = static_cast<uint8_t>(next[0] + 1);
        next[2] = 0;
      }
      return next;
    }
    if (seat != s[1])
      return Error("not allowed");
    next[0] = static_cast<uint8_t>(next[0] + 1);
    next[1] = static_cast<uint8_t>((seat + 1) % 3);
    next[3] = static_cast<uint8_t>(next[3] + move[0]);
    return next;
  }
  std::optional<Outcome> outcome(std::span<const uint8_t> s) const override {
    if (s[0] < 30)
      return std::nullopt;
    return Outcome{Outcome::Kind::Won, {static_cast<Seat>(s[3] % 3)}};
  }
};

constexpr size_t kDevices = 5;
const PlayerId kZero{"zero"}, kOne{"one"}, kTwo{"two"};
const PlayerId kPeople[kDevices] = {kZero, kZero, kOne, kTwo, kTwo};
const Seat kSeatOf[kDevices] = {0, 0, 1, 2, 2};

bool isNew(Receipt r) {
  return r == Receipt::Taken || r == Receipt::Kept || r == Receipt::Held || r == Receipt::OutOfStep;
}

struct Sent {
  size_t from;
  Bytes record;
};

bool same(const Match& a, const Match& b) {
  return a.length() == b.length() && a.state() == b.state() && a.outcome() == b.outcome();
}

bool ended(const Match& m) {
  return MatchProbe::endedByEndMoves(m);
}

// Counts, printed at exit with MATCH3_STATS=1: runs where an ending of end moves stood on a device; records one
// device took while an ending stood; endings opened again by two seats or more (allowed); runs whose final log has a fork
// a seat made (more than one move of one seat at one index).
struct Stats {
  size_t runs = 0, reopenedByAnswer = 0, reopenedByPlayOn = 0, endedRuns = 0, takenWhileEnded = 0, reopenedByMore = 0,
         forkedRuns = 0, endedFinal = 0;
  ~Stats() {
    const char* v = std::getenv("MATCH3_STATS");
    if (v && v[0] == '1')
      std::fprintf(stderr,
                   "match3: runs %zu, ending stood %zu, records taken while ended %zu, reopened by 2+ %zu, "
                   "runs with a seat's fork %zu, ended at the end %zu, reopened by one seat answering a fork %zu, by "
                   "the last seat playing on %zu\n",
                   runs, endedRuns, takenWhileEnded, reopenedByMore, forkedRuns, endedFinal, reopenedByAnswer,
                   reopenedByPlayOn);
  }
} stats;

const bool kTrace = [] {
  const char* v = std::getenv("MATCH3_TRACE");
  return v && v[0] == '1';
}();

void traceRecord(const char* what, size_t d, size_t k, const Bytes& b) {
  if (!kTrace)
    return;
  const auto record = decode(b);
  const MoveHash h = moveHashOf(b);
  if (record && std::holds_alternative<Move>(*record)) {
    const Move& m = std::get<Move>(*record);
    std::fprintf(stderr, "%s dev%zu rec%zu: idx %llu seat %u act %u hash %02x%02x prev %02x%02x\n", what, d, k,
                 static_cast<unsigned long long>(m.index), unsigned(m.seat), unsigned(m.action), h.bytes[0], h.bytes[1],
                 m.previous.bytes[0], m.previous.bytes[1]);
  } else {
    std::fprintf(stderr, "%s dev%zu rec%zu: not a move\n", what, d, k);
  }
}

void traceMatch(const char* what, size_t d, const Match& m) {
  if (!kTrace)
    return;
  std::fprintf(stderr, "  %s dev%zu: length %llu outcome %d ended %d log", what, d,
               static_cast<unsigned long long>(m.length()), m.outcome() ? int(m.outcome()->kind) : -1,
               int(MatchProbe::endedByEndMoves(m)));
  for (uint64_t k = 0; k < m.length(); ++k) {
    const MoveHash h = MatchProbe::logAt(m, k);
    std::fprintf(stderr, " %02x%02x", h.bytes[0], h.bytes[1]);
  }
  std::fprintf(stderr, "\n");
}

Digest commitmentFor(const MatchId& match, uint64_t exchange, Seat seat, const Digest& secret, uint8_t choice) {
  std::array<uint8_t, 8> at{};
  for (int k = 0; k < 8; ++k)
    at[7 - k] = static_cast<uint8_t>(exchange >> (8 * k));
  const uint8_t s = seat;
  return labelledHash(label::kCommit, {std::span<const uint8_t>(match.bytes), at, std::span<const uint8_t>(&s, 1),
                                       std::span<const uint8_t>(secret), std::span(&choice, 1)});
}

[[noreturn]] void fail(int why) {
  std::fprintf(stderr, "match3: check %d failed\n", why);
  std::abort();
}

} // namespace
} // namespace pp::play

using namespace pp::play;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  // The first byte picks the game: the ring (even) or the ring with sealed rounds (odd).
  if (size == 0)
    return 0;
  std::shared_ptr<const Rules> rules;
  if (data[0] % 2 == 0)
    rules = std::make_shared<const Ring>();
  else
    rules = std::make_shared<const SealedRing>();
  ++data;
  --size;
  pp::play::testing::Counting random{1};
  auto invited = Match::invite(rules, {kZero, kOne, kTwo}, kZero, {}, pp::play::testing::seedOf(kZero), random);
  if (!invited)
    fail(1);
  std::optional<Match> devices[kDevices];
  Bytes stored[kDevices];
  devices[0].emplace(std::move(*invited));
  stored[0] = devices[0]->keep();
  const Bytes invitation = devices[0]->takeOutbox().front();
  for (size_t d = 1; d < kDevices; ++d) {
    auto opened = Match::open(invitation, kZero, rules, kPeople[d], pp::play::testing::seedOf(kPeople[d]));
    if (!opened)
      fail(2);
    devices[d].emplace(std::move(*opened));
  }

  std::vector<Sent> sent;
  std::set<size_t> forged;          // the reveals sent not following the kit, by place in `sent`
  std::vector<bool> seen[kDevices]; // which records each device was given
  // Per device: while an ending stands, the seats whose records it has taken since.
  std::optional<std::set<Seat>> since[kDevices];
  bool everEnded = false;
  ++stats.runs;

  auto watch = [&](size_t d) {
    if (!ended(*devices[d])) {
      since[d].reset();
    } else if (!since[d]) {
      since[d].emplace();
      everEnded = true;
    }
  };
  auto give = [&](size_t d, size_t k) {
    if (sent[k].from == d && seen[d].size() > k && seen[d][k])
      return Receipt::Duplicate;
    if (seen[d].size() < sent.size())
      seen[d].resize(sent.size(), false);
    seen[d][k] = true;
    const bool wasEnded = since[d].has_value();
    std::vector<MoveHash> before;
    for (size_t i = 0; i < devices[d]->length(); ++i)
      before.push_back(MatchProbe::logAt(*devices[d], i));
    traceRecord("give", d, k, sent[k].record);
    const Receipt r = devices[d]->receive(kPeople[sent[k].from], sent[k].record);
    traceMatch("after", d, *devices[d]);
    if (wasEnded && isNew(r)) {
      ++stats.takenWhileEnded;
      since[d]->insert(kSeatOf[sent[k].from]);
      const bool open = !devices[d]->outcome();
      if (open && since[d]->size() > 1)
        ++stats.reopenedByMore;
      if (open && since[d]->size() <= 1) {
        // Where the new log leaves the old, which seats moved on it: one seat alone forking its own moves fails; a
        // branch holding another seat's move too (an answer to a fork held before) is counted.
        const Match& m = *devices[d];
        size_t f = 0;
        while (f < before.size() && f < MatchProbe::settled(m) && MatchProbe::logAt(m, f) == before[f])
          ++f;
        // One excuse only: every seat has a move on the log from where it left the old one.
        if (MatchProbe::seatsOnLogFrom(m, f) < 3)
          fail(3); // the match came back without every seat
        if (f == before.size())
          ++stats.reopenedByPlayOn;
        else
          ++stats.reopenedByAnswer;
      }
    }
    watch(d);
    return r;
  };
  auto collect = [&] {
    for (size_t d = 0; d < kDevices; ++d) {
      if (devices[d]->hasOutbox()) {
        stored[d] = devices[d]->keep();
      }
      for (Bytes& b : devices[d]->takeOutbox()) {
        traceRecord("sent", d, sent.size(), b);
        sent.push_back({d, std::move(b)});
        if (seen[d].size() < sent.size())
          seen[d].resize(sent.size(), false);
        seen[d][sent.size() - 1] = true;
      }
      watch(d);
    }
  };
  auto deliverTo = [&](size_t d, std::optional<Seat> only) {
    for (size_t k = 0; k < sent.size(); ++k)
      if (sent[k].from != d && (!only || kSeatOf[sent[k].from] == *only) && (seen[d].size() <= k || !seen[d][k]))
        give(d, k);
  };
  auto restart = [&](size_t d) {
    auto again = stored[d].empty()
                     ? Match::open(invitation, kZero, rules, kPeople[d], pp::play::testing::seedOf(kPeople[d]))
                     : Match::resume(invitation, stored[d], rules, kPeople[d], pp::play::testing::seedOf(kPeople[d]));
    if (!again)
      fail(4);
    devices[d].emplace(std::move(*again));
    since[d].reset();
    watch(d);
    for (size_t k = 0; k < sent.size() && k < seen[d].size(); ++k)
      if (seen[d][k])
        (void)devices[d]->receive(kPeople[sent[k].from], sent[k].record);
    since[d].reset();
    watch(d);
  };

  for (size_t i = 0; i < size; ++i) {
    const uint8_t byte = data[i];
    if (byte < 0xa0) {
      Match& m = *devices[byte / 0x20];
      const uint8_t n = byte % 3 + 1;
      if (m.due() == Due::Accept) {
        (void)m.accept();
      } else if (m.due() == Due::Play) {
        (void)m.play(std::span(&n, 1));
      } else if (m.due() == Due::Commit) {
        (void)m.commit(std::span(&n, 1));
      } else if (m.due() == Due::Reveal) {
        (void)m.reveal();
      }
    } else if (byte < 0xb4) {
      Match& m = *devices[(byte - 0xa0) % 5];
      switch ((byte - 0xa0) / 5) {
        case 0:
          (void)m.giveUp();
          break;
        case 1:
          (void)m.offerDraw();
          break;
        case 2:
          (void)m.acceptDraw();
          break;
        default:
          (void)m.end();
          break;
      }
    } else if (byte < 0xb9) {
      collect();
      deliverTo(byte - 0xb4, std::nullopt);
    } else if (byte < 0xc8) {
      collect();
      deliverTo((byte - 0xb9) % 5, static_cast<Seat>((byte - 0xb9) / 5));
    } else if (byte < 0xcd) {
      collect();
      for (size_t d = 0; d < kDevices; ++d)
        deliverTo(d, std::nullopt);
    } else if (byte < 0xd2) {
      restart(byte - 0xcd);
    } else if (byte < 0xd7) {
      collect();
      const size_t kind = byte - 0xd2;
      const Seat seat = static_cast<Seat>(kind < 3 ? kind : (i + kind - 3) % 3);
      const size_t from = seat == 0 ? 0 : seat == 1 ? 2 : 3; // a device of the seat's person
      std::optional<Move> commit;
      for (size_t k = sent.size(); k-- > 0 && !commit;) {
        const auto record = decode(sent[k].record);
        if (record && std::holds_alternative<Move>(*record) && std::get<Move>(*record).action == Action::Commit &&
            std::get<Move>(*record).seat == seat)
          commit = std::get<Move>(*record);
      }
      std::optional<Move> named;
      for (size_t k = sent.size(); commit && k-- > 0 && !named;) {
        const auto record = decode(sent[k].record);
        if (record && std::holds_alternative<Move>(*record) && std::get<Move>(*record).action == Action::Reveal &&
            std::get<Move>(*record).index == commit->index + 1 && std::get<Move>(*record).seat != seat)
          named = std::get<Move>(*record);
      }
      if (named) {
        Digest secret{};
        secret[0] = 0xf0;
        secret[1] = byte;
        secret[2] = static_cast<uint8_t>(i);
        const uint8_t choice = byte % 3 + 1;
        const Digest value = commitmentFor(devices[0]->id(), commit->index, seat, secret, choice);
        Move second = *commit;
        second.payload.assign(value.begin(), value.end());
        Move reveal = *named;
        reveal.seat = seat;
        reveal.payload.assign(secret.begin(), secret.end());
        reveal.payload.push_back(choice);
        const Bytes secondBytes = *encode(second);
        sent.push_back({from, secondBytes});
        sent.push_back({from, *encode(reveal)});
        forged.insert(sent.size() - 1);
        if (kind >= 3) {
          // The step of the second commitment and each other seat's lowest naming the same step.
          std::optional<MoveHash> lowest[3];
          for (const Sent& x : sent) {
            const auto record = decode(x.record);
            if (!record || !std::holds_alternative<Move>(*record))
              continue;
            const Move& m = std::get<Move>(*record);
            const MoveHash h = moveHashOf(x.record);
            if (m.action == Action::Commit && m.index == commit->index && m.previous == commit->previous &&
                m.seat < 3 && m.seat != seat && (!lowest[m.seat] || h < *lowest[m.seat]))
              lowest[m.seat] = h;
          }
          lowest[seat] = moveHashOf(secondBytes);
          if (lowest[0] && lowest[1] && lowest[2]) {
            Move nothing = reveal;
            nothing.previous = stepHashOf(std::vector<MoveHash>{*lowest[0], *lowest[1], *lowest[2]});
            nothing.payload[3] ^= 0x5a; // opens nothing
            sent.push_back({from, *encode(nothing)});
            forged.insert(sent.size() - 1);
          }
        }
      }
    }
    collect();
  }
  // Every device given every record again until a pass brings nothing new and sends nothing.
  for (size_t pass = 0;; ++pass) {
    if (pass > kDevices * sent.size() + 2)
      fail(5);
    const size_t before = sent.size();
    bool fresh = false;
    for (size_t d = 0; d < kDevices; ++d)
      for (size_t k = 0; k < sent.size(); ++k)
        fresh = isNew(give(d, k)) || fresh;
    collect();
    if (!fresh && sent.size() == before)
      break;
  }
  if (everEnded)
    ++stats.endedRuns;
  if (ended(*devices[0]))
    ++stats.endedFinal;
  {
    std::set<std::pair<uint64_t, Seat>> one;
    bool forked = false;
    std::set<pp::play::MoveHash> distinct;
    for (const Sent& s : sent) {
      const auto record = decode(s.record);
      if (!record || !std::holds_alternative<Move>(*record))
        continue;
      const Move& m = std::get<Move>(*record);
      if (m.action == Action::End || !distinct.insert(moveHashOf(s.record)).second)
        continue;
      forked = !one.insert({m.index, m.seat}).second || forked;
    }
    if (forked)
      ++stats.forkedRuns;
  }
  for (size_t d = 0; d < kDevices; ++d) {
    traceMatch("before zero", d, *devices[d]);
    const bool ok = MatchProbe::settlesAsFromZero(*devices[d]);
    traceMatch("from zero", d, *devices[d]);
    if (kTrace && devices[d]->outOfStep())
      std::fprintf(stderr, "  out of step\n");
    if (!ok)
      fail(6);
  }
  for (size_t d = 1; d < kDevices; ++d)
    if (!same(*devices[0], *devices[d]))
      fail(7);
  for (const bool reversed : {false, true}) {
    auto fresh = Match::open(invitation, kZero, rules, kOne, pp::play::testing::seedOf(kOne));
    if (!fresh)
      fail(8);
    for (bool more = true; more;) {
      more = false;
      for (size_t k = 0; k < sent.size(); ++k) {
        const Sent& s = sent[reversed ? sent.size() - 1 - k : k];
        more = isNew(fresh->receive(kPeople[s.from], s.record)) || more;
      }
    }
    if (!same(*fresh, *devices[0]) || !MatchProbe::settlesAsFromZero(*fresh))
      fail(9);
  }
  // Without seat 1's reveals of its second commitments, which steps of commitments the kit's reveals name are held;
  // with them, each still is, unless two seats or more have several commitments their own reveals open there.
  if (!forged.empty()) {
    auto without = Match::open(invitation, kZero, rules, kOne, pp::play::testing::seedOf(kOne));
    if (!without)
      fail(8);
    for (bool more = true; more;) {
      more = false;
      for (size_t k = 0; k < sent.size(); ++k)
        if (!forged.contains(k))
          more = isNew(without->receive(kPeople[sent[k].from], sent[k].record)) || more;
    }
    for (size_t k = 0; k < sent.size(); ++k) {
      const auto record = decode(sent[k].record);
      if (forged.contains(k) || !record || !std::holds_alternative<Move>(*record))
        continue;
      const Move& m = std::get<Move>(*record);
      if (m.action != Action::Reveal || m.index < 2)
        continue;
      // The step it names, if held without them, and the lowest step under it they took away: the step under that
      // must have two seats or more with several commitments their reveals open.
      uint64_t index = m.index - 1;
      MoveHash step = m.previous;
      if (!MatchProbe::holdsStep(*without, index, step) || MatchProbe::holdsStep(*devices[0], index, step))
        continue;
      std::optional<MoveHash> under = MatchProbe::stepBefore(*without, index, step);
      while (index > 1 && under && !MatchProbe::holdsStep(*devices[0], index - 1, *under)) {
        --index;
        step = *under;
        under = MatchProbe::stepBefore(*without, index, step);
      }
      if (!under || !MatchProbe::ambiguousAfter(*devices[0], index - 1, *under))
        fail(10); // a reveal not following the kit took away a step of commitments the kit revealed on
    }
  }
  return 0;
}
