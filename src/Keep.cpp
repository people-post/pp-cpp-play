// What a device keeps to go on after a restart (docs/KIT.md § What a product keeps): `Match::keep` and
// `Match::resume`. The bytes are this device's own; they never travel.
//
//   u8 version (1) · 32 match · u8 has start secret [· 32 secret]
//   · u64 n, n × (32 secret · bytes choice · u64 m, m × 32)    the secrets not finished with, and their commits
//   · u64 n, n × 32                                              own moves that may still be made again
//   · u64 n, n × 32                                              of those, the ones already made again
//   · u64 n, n × bytes                                           the outbox

#include "common/Serialize.hpp"
#include "play/Match.h"

#include <algorithm>
#include <sstream>

namespace pp::play {
namespace {

constexpr uint8_t kKeptVersion = 1;

} // namespace

bool Match::revealed(const Secret& secret) const {
  // This device's reveal of it is on the log, the exchange it was in has ended, and a move of another seat stands
  // after it, so it is final (docs/KIT.md § The log).
  Bytes payload(secret.secret.begin(), secret.secret.end());
  payload.insert(payload.end(), secret.choice.begin(), secret.choice.end());
  for (uint64_t i = 0; i < log_.size(); ++i) {
    const Move& m = moves_.at(i).at(log_[i]).move;
    if (m.seat != self_ || m.action != Action::Reveal || m.payload != payload)
      continue;
    if (position_.exchange && position_.exchange->begun <= i)
      return false; // its exchange is still open
    return anotherSeatAfter(i);
  }
  return false;
}

bool Match::anotherSeatAfter(uint64_t index) const {
  for (uint64_t j = index + 1; j < log_.size(); ++j) {
    if (moves_.at(j).at(log_[j]).move.seat != self_)
      return true;
  }
  return false;
}

bool Match::deadCommit(const MoveHash& commit) const {
  // Lost for good, by the tie rule (docs/KIT.md § The log): the move picked at its index is built on by a fitting move
  // of another seat and has the lower hash, so no record still to come can put this one there (a build on it would
  // only tie, and the lower hash stands); and it is not to be made again (only a lost move at the log's latest index
  // is, once). One not held (not received back yet) may still come: not dead.
  for (const auto& [index, bucket] : moves_) {
    if (!bucket.contains(commit))
      continue;
    if (index >= log_.size() || log_[index] == commit)
      return false;
    if (index + 1 == log_.size() && !resent_.contains(commit))
      return false;
    const MoveHash& pick = log_[index];
    return pick < commit && builtOnByAnother(index);
  }
  return false;
}

bool Match::builtOnByAnother(uint64_t index) const {
  // Whether a held move of another seat at the next index fits after the move picked at `index` and builds on it.
  const auto next = moves_.find(index + 1);
  if (next == moves_.end() || index + 1 >= positions_.size())
    return false;
  const Seat seat = moves_.at(index).at(log_[index]).move.seat;
  for (const auto& [hash, n] : next->second) {
    if (n.move.previous == log_[index] && n.move.seat != seat && fits(n, index + 1, positions_[index + 1]) == Fit::Yes)
      return true;
  }
  return false;
}

bool Match::finished(const Secret& s) const {
  // Used: revealed for good. Or unusable: every commit made from it is dead (another device of this person, say,
  // committed for the seat in that exchange).
  if (revealed(s))
    return true;
  return !s.commits.empty() &&
         std::all_of(s.commits.begin(), s.commits.end(), [this](const MoveHash& h) { return deadCommit(h); });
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
  const bool start = startSecret_ && !started();
  ar& static_cast<uint8_t>(start ? 1 : 0);
  if (start)
    ar&* startSecret_;
  std::vector<const Secret*> open;
  for (const Secret& sc : secrets_) {
    if (!finished(sc))
      open.push_back(&sc);
  }
  ar& static_cast<uint64_t>(open.size());
  for (const Secret* sc : open) {
    ar & sc->secret;
    ar & sc->choice;
    std::vector<const MoveHash*> commits;
    for (const MoveHash& h : sc->commits)
      if (!deadCommit(h))
        commits.push_back(&h);
    ar& static_cast<uint64_t>(commits.size());
    for (const MoveHash* h : commits)
      ar & h->bytes;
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
  const std::string s = os.str();
  return Bytes(s.begin(), s.end());
}

Roe<Match> Match::resume(std::span<const uint8_t> invitation, std::span<const uint8_t> kept,
                         std::shared_ptr<const Rules> rules, PlayerId self) {
  auto record = decode(invitation);
  if (!record || !std::holds_alternative<Invitation>(*record))
    return Error("not an invitation");
  const Invitation& inv = std::get<Invitation>(*record);
  auto opened = open(invitation, inv.players[inv.inviter], std::move(rules), std::move(self));
  if (!opened)
    return opened.error();
  Match m = std::move(*opened);

  const auto refused = [](const std::string& why) { return Error("kept bytes refused: " + why); };
  std::istringstream is(std::string(reinterpret_cast<const char*>(kept.data()), kept.size()));
  InputArchive ar(is);
  uint8_t version = 0, start = 0;
  Digest match{};
  ar & version;
  ar & match;
  ar & start;
  if (ar.failed() || version != kKeptVersion)
    return refused("not version " + std::to_string(kKeptVersion));
  if (match != m.id_.bytes)
    return refused("another match");
  if (start > 1)
    return refused("malformed");
  if (start == 1) {
    Digest secret{};
    ar & secret;
    if (ar.failed() || m.self_ != m.invitation_.inviter || startCommitment(secret) != m.invitation_.start)
      return refused("a start secret that is not this match's");
    m.startSecret_ = secret;
  }
  uint64_t n = 0;
  ar & n;
  if (ar.failed() || n > limit::kKeptEntries)
    return refused("commitments");
  for (uint64_t i = 0; i < n; ++i) {
    Secret sc;
    uint64_t commits = 0;
    ar & sc.secret;
    ar & sc.choice;
    ar & commits;
    if (ar.failed() || sc.choice.size() > limit::kSealedBytes || commits == 0 || commits > limit::kCommitsPerSecret)
      return refused("a commitment");
    for (uint64_t k = 0; k < commits; ++k) {
      MoveHash h;
      ar & h.bytes;
      sc.commits.insert(h);
    }
    m.secrets_.push_back(std::move(sc));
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
  if (ar.failed() || !ar.exactEnd())
    return refused("cut short or followed by bytes");
  return m;
}

} // namespace pp::play
