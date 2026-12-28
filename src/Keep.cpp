// What a device keeps to go on after a restart (docs/KIT.md § What a product keeps): `Match::keep` and
// `Match::resume`. The bytes are this device's own; they never travel. They hold no secret: every secret is derived
// again from the seed (pp-specs PL010).
//
//   u8 version (3) · 32 match
//   · u64 n, n × (bytes choice · u64 m, m × (32 · u64 index))   the sealed choices not finished with, and their commits
//   · u64 n, n × 32                                              own moves that may still be made again
//   · u64 n, n × 32                                              of those, the ones already made again
//   · u64 n, n × bytes                                           the outbox
//   · u64 n, n × (u64 begun · 32 before · 32 step)               where it revealed, in exchanges not finished with

#include "common/Serialize.hpp"
#include "play/Match.h"

#include <algorithm>
#include <sstream>

namespace pp::play {
namespace {

// 4 from 0.7.0: a match kept by 0.6.0, whose reveals carry no list, is not resumed (README § Versions).
constexpr uint8_t kKeptVersion = 4;

} // namespace

bool Match::finished(const Sealed& s) const {
  // Done with on the settled log's evidence: an own reveal stands after every commit made from the choice, in an
  // exchange that has ended, with a move of another seat after it. Either it is the choice's own reveal (used), or
  // another device of the person revealed for the seat in a later place (the choice can no longer be revealed). Or
  // the match has ended. A commit not received back yet keeps the choice.
  if (position_.outcome)
    return true;
  uint64_t last = 0;
  for (const auto& [hash, index] : s.commits) {
    const auto bucket = moves_.find(index);
    if (bucket == moves_.end() || !bucket->second.contains(hash))
      return false;
    last = std::max(last, index);
  }
  for (uint64_t i = last + 1; i < log_.size(); ++i) {
    for (const MoveHash& h : log_[i].moves) {
      const Move& m = moves_.at(i).at(h).move;
      if (m.seat != self_ || m.action != Action::Reveal)
        continue;
      if (position_.exchange && position_.exchange->begun <= i)
        return false; // its exchange is still open
      return anotherSeatAfter(i);
    }
  }
  return false;
}

bool Match::finished(const RevealedOn& r) const {
  // Done with once its step of commitments stands and the exchange has ended there: the step of reveals is complete,
  // so a step of commitments beside it weighs less. While another branch stands, the log may come back.
  if (position_.outcome)
    return true;
  // Kept bytes come from a store outside the kit: `begun` may be any value, so the bound is written not to wrap.
  if (log_.size() < 2 || r.begun > log_.size() - 2 || log_[r.begun - 1].hash != r.before ||
      log_[r.begun].hash != r.step)
    return false;
  return !position_.exchange || position_.exchange->begun != r.begun;
}

bool Match::anotherSeatAfter(uint64_t index) const {
  for (uint64_t j = index + 1; j < log_.size(); ++j) {
    for (const MoveHash& h : log_[j].moves)
      if (moves_.at(j).at(h).move.seat != self_)
        return true;
  }
  return false;
}

std::vector<MoveHash> Match::ownStillMatter(const std::set<MoveHash>& hashes) const {
  // An own move is dropped only when it is known to stand at an index before the log's latest: it can no longer be
  // made again (docs/KIT.md § The log). One not received back yet stays.
  const uint64_t latest = log_.empty() ? 0 : log_.size() - 1;
  std::vector<MoveHash> out;
  for (const MoveHash& h : hashes) {
    bool old = false;
    for (auto it = moves_.begin(); it != moves_.end() && it->first < latest && !old; ++it)
      old = it->second.contains(h);
    if (!old)
      out.push_back(h);
  }
  return out;
}

Bytes Match::keep() const {
  std::ostringstream os;
  OutputArchive ar(os);
  ar & kKeptVersion;
  ar & id_.bytes;
  std::vector<const Sealed*> open;
  for (const Sealed& sc : sealed_) {
    if (!finished(sc))
      open.push_back(&sc);
  }
  ar& static_cast<uint64_t>(open.size());
  for (const Sealed* sc : open) {
    ar & sc->choice;
    ar& static_cast<uint64_t>(sc->commits.size());
    for (const auto& [hash, index] : sc->commits) {
      ar & hash.bytes;
      ar & index;
    }
  }
  for (const auto* set : {&own_, &resent_}) {
    const auto hashes = ownStillMatter(*set);
    ar& static_cast<uint64_t>(hashes.size());
    for (const MoveHash& h : hashes)
      ar & h.bytes;
  }
  ar& static_cast<uint64_t>(outbox_.size());
  for (const Bytes& r : outbox_)
    ar & r;
  std::vector<const RevealedOn*> revealed;
  for (const RevealedOn& r : revealedOn_) {
    if (!finished(r))
      revealed.push_back(&r);
  }
  ar& static_cast<uint64_t>(revealed.size());
  for (const RevealedOn* r : revealed) {
    ar & r->begun;
    ar & r->before.bytes;
    ar & r->step.bytes;
  }
  const std::string s = os.str();
  return Bytes(s.begin(), s.end());
}

Roe<Match> Match::resume(std::span<const uint8_t> invitation, std::span<const uint8_t> kept,
                         std::shared_ptr<const Rules> rules, PlayerId self, const Seed& seed) {
  auto record = decode(invitation);
  if (!record || !std::holds_alternative<Invitation>(*record))
    return Error("not an invitation");
  const Invitation& inv = std::get<Invitation>(*record);
  auto opened = open(invitation, inv.players[inv.inviter], std::move(rules), std::move(self), seed);
  if (!opened)
    return opened.error();
  Match m = std::move(*opened);

  const auto refused = [](const std::string& why) { return Error("kept bytes refused: " + why); };
  std::istringstream is(std::string(reinterpret_cast<const char*>(kept.data()), kept.size()));
  InputArchive ar(is);
  uint8_t version = 0;
  Digest match{};
  ar & version;
  ar & match;
  if (ar.failed() || version != kKeptVersion)
    return refused("not version " + std::to_string(kKeptVersion));
  if (match != m.id_.bytes)
    return refused("another match");
  uint64_t n = 0;
  ar & n;
  if (ar.failed() || n > limit::kKeptEntries)
    return refused("sealed choices");
  for (uint64_t i = 0; i < n; ++i) {
    Sealed sc;
    uint64_t commits = 0;
    ar & sc.choice;
    ar & commits;
    if (ar.failed() || sc.choice.size() > limit::kSealedBytes || commits == 0 || commits > limit::kCommitsPerChoice)
      return refused("a sealed choice");
    for (uint64_t k = 0; k < commits; ++k) {
      MoveHash h;
      uint64_t index = 0;
      ar & h.bytes;
      ar & index;
      if (ar.failed() || index == 0 || !sc.commits.emplace(h, index).second)
        return refused("a sealed choice's commits");
    }
    m.sealed_.push_back(std::move(sc));
  }
  for (auto* set : {&m.own_, &m.resent_}) {
    ar & n;
    if (ar.failed() || n > limit::kKeptEntries)
      return refused("move hashes");
    for (uint64_t i = 0; i < n; ++i) {
      MoveHash h;
      ar & h.bytes;
      set->insert(h);
    }
  }
  ar & n;
  if (ar.failed() || n > limit::kKeptEntries)
    return refused("the outbox");
  for (uint64_t i = 0; i < n; ++i) {
    Bytes r;
    ar & r;
    if (ar.failed() || r.size() > limit::kRecordBytes)
      return refused("the outbox");
    m.outbox_.push_back(std::move(r));
  }
  ar & n;
  if (ar.failed() || n > limit::kKeptEntries)
    return refused("where it revealed");
  for (uint64_t i = 0; i < n; ++i) {
    RevealedOn r;
    ar & r.begun;
    ar & r.before.bytes;
    ar & r.step.bytes;
    if (ar.failed() || r.begun == 0)
      return refused("where it revealed");
    m.revealedOn_.push_back(r);
  }
  if (ar.failed() || !ar.exactEnd())
    return refused("cut short or followed by bytes");
  return m;
}

} // namespace pp::play
