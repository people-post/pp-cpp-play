// What a device keeps to go on after a restart (docs/KIT.md § What a product keeps): `Match::keep` and
// `Match::resume`. The bytes are this device's own; they never travel.
//
//   u8 version (1) · 32 match · u8 has start secret [· 32 secret]
//   · u64 n, n × (u64 exchange · 32 secret · bytes choice)     the commitments not done with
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

bool Match::doneWith(const Digest& secret, const Bytes& choice) const {
  // On the log's evidence alone (never on what has not come yet): this device's reveal of it is on the log, the
  // exchange it was in has ended, and a move of another seat stands after it, so it is final (docs/KIT.md § The log).
  Bytes payload(secret.begin(), secret.end());
  payload.insert(payload.end(), choice.begin(), choice.end());
  for (uint64_t i = 0; i < log_.size(); ++i) {
    const Move& m = moves_.at(i).at(log_[i]).move;
    if (m.seat != self_ || m.action != Action::Reveal || m.payload != payload)
      continue;
    if (position_.exchange && position_.exchange->begun <= i)
      return false; // its exchange is still open
    for (uint64_t j = i + 1; j < log_.size(); ++j) {
      if (moves_.at(j).at(log_[j]).move.seat != self_)
        return true;
    }
    return false;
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
  const bool start = startSecret_ && !started();
  ar& static_cast<uint8_t>(start ? 1 : 0);
  if (start)
    ar&* startSecret_;
  std::vector<std::pair<uint64_t, const std::pair<Digest, Bytes>*>> open;
  for (const auto& [exchange, sc] : committed_) {
    if (!doneWith(sc.first, sc.second))
      open.emplace_back(exchange, &sc);
  }
  ar& static_cast<uint64_t>(open.size());
  for (const auto& [exchange, sc] : open) {
    ar & exchange;
    ar & sc->first;
    ar & sc->second;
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
    uint64_t exchange = 0;
    Digest secret{};
    Bytes choice;
    ar & exchange;
    ar & secret;
    ar & choice;
    if (ar.failed() || choice.size() > limit::kSealedBytes)
      return refused("a commitment");
    m.committed_[exchange] = {secret, std::move(choice)};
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
