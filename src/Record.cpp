#include "play/Record.h"

#include "common/Serialize.hpp"

#include <algorithm>
#include <optional>
#include <set>
#include <sstream>

namespace pp::play {
namespace {

enum class Kind : uint8_t { Invitation = 1, Acceptance = 2, Move = 3 };

Error fault(RecordFault f, std::string message) {
  return Error(static_cast<int32_t>(f), std::move(message));
}

bool validGame(const std::string& game) {
  if (game.empty() || game.size() > limit::kGameBytes) {
    return false;
  }
  return std::all_of(game.begin(), game.end(),
                     [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; });
}

bool validPlayers(const std::vector<PlayerId>& players) {
  if (players.size() < limit::kMinPlayers || players.size() > limit::kMaxPlayers) {
    return false;
  }
  std::set<std::string> seen;
  for (const PlayerId& p : players) {
    if (p.value.empty() || p.value.size() > limit::kPlayerIdBytes || !seen.insert(p.value).second) {
      return false;
    }
  }
  return true;
}

bool validAction(uint8_t a) {
  return a >= static_cast<uint8_t>(Action::Play) && a <= static_cast<uint8_t>(Action::End);
}

/** Whether a move lists the moves of the step it names: a reveal after index 0 (docs/FORMAT.md § Move). */
bool listsItsStep(const Move& move) {
  return move.action == Action::Reveal && move.index > 0;
}

/** A move's payload as its action needs it (docs/FORMAT.md § Move). */
bool validPayload(Action action, const Bytes& payload) {
  if (payload.size() > limit::kPayloadBytes) {
    return false;
  }
  switch (action) {
    case Action::Play:
      return true;
    case Action::Commit:
      return payload.size() == limit::kSecretBytes;
    case Action::Reveal:
      return payload.size() >= limit::kSecretBytes;
    case Action::GiveUp:
    case Action::OfferDraw:
    case Action::AcceptDraw:
    case Action::End:
      return payload.empty();
  }
  return false;
}

/** Why a record is not one the format allows, or nothing. */
std::optional<std::string> outOfLimits(const Record& record) {
  if (const auto* inv = std::get_if<Invitation>(&record)) {
    if (!validGame(inv->game))
      return "game id";
    if (inv->rules == 0)
      return "rules version";
    if (inv->options.size() > limit::kOptionsBytes)
      return "options";
    if (!validPlayers(inv->players))
      return "players";
    if (inv->inviter >= inv->players.size())
      return "inviter seat";
    return std::nullopt;
  }
  if (const auto* acc = std::get_if<Acceptance>(&record)) {
    (void)acc; // a seat is checked against its match, which the bytes alone do not name
    return std::nullopt;
  }
  const auto& move = std::get<Move>(record);
  if (!validPayload(move.action, move.payload))
    return "payload";
  if (listsItsStep(move)
          ? move.step.empty() || move.step.size() > limit::kMaxPlayers || stepHashOf(move.step) != move.previous
          : !move.step.empty())
    return "step";
  return std::nullopt;
}

} // namespace

Roe<Bytes> encode(const Record& record) {
  if (auto why = outOfLimits(record)) {
    return fault(RecordFault::OutOfLimits, "a record's " + *why + " is outside the format's limits");
  }
  std::ostringstream os;
  OutputArchive ar(os);
  ar & kFormatVersion;
  if (const auto* inv = std::get_if<Invitation>(&record)) {
    ar& static_cast<uint8_t>(Kind::Invitation);
    ar & inv->game;
    ar & inv->rules;
    ar & inv->options;
    std::vector<std::string> players;
    for (const PlayerId& p : inv->players) {
      players.push_back(p.value);
    }
    ar & players;
    ar & inv->inviter;
    ar & inv->start;
    ar & inv->nonce;
  } else if (const auto* acc = std::get_if<Acceptance>(&record)) {
    ar& static_cast<uint8_t>(Kind::Acceptance);
    ar & acc->match.bytes;
    ar & acc->seat;
    ar & acc->secret;
  } else {
    const auto& move = std::get<Move>(record);
    ar& static_cast<uint8_t>(Kind::Move);
    ar & move.match.bytes;
    ar & move.index;
    ar & move.previous.bytes;
    ar & move.seat;
    ar & move.state.bytes;
    ar& static_cast<uint8_t>(move.action);
    ar & move.payload;
    if (listsItsStep(move)) {
      ar& static_cast<uint8_t>(move.step.size());
      for (const MoveHash& h : move.step)
        ar & h.bytes;
    }
  }
  const std::string s = os.str();
  if (s.size() > limit::kRecordBytes) {
    return fault(RecordFault::TooLarge, "a record over " + std::to_string(limit::kRecordBytes) + " bytes");
  }
  return Bytes(s.begin(), s.end());
}

Roe<Record> decode(std::span<const uint8_t> bytes) {
  if (bytes.size() > limit::kRecordBytes) {
    return fault(RecordFault::TooLarge, "a record over " + std::to_string(limit::kRecordBytes) + " bytes");
  }
  std::istringstream is(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
  InputArchive ar(is);
  uint8_t version = 0, kind = 0;
  ar & version;
  ar & kind;
  if (ar.failed()) {
    return fault(RecordFault::Malformed, "a record cut short");
  }
  if (version != kFormatVersion) {
    return fault(RecordFault::UnknownVersion, "record version " + std::to_string(version));
  }
  Record record;
  switch (static_cast<Kind>(kind)) {
    case Kind::Invitation: {
      Invitation inv;
      std::vector<std::string> players;
      ar & inv.game;
      ar & inv.rules;
      ar & inv.options;
      ar & players;
      ar & inv.inviter;
      ar & inv.start;
      ar & inv.nonce;
      for (std::string& p : players) {
        inv.players.push_back(PlayerId{std::move(p)});
      }
      record = std::move(inv);
      break;
    }
    case Kind::Acceptance: {
      Acceptance acc;
      ar & acc.match.bytes;
      ar & acc.seat;
      ar & acc.secret;
      record = acc;
      break;
    }
    case Kind::Move: {
      Move move;
      uint8_t action = 0;
      ar & move.match.bytes;
      ar & move.index;
      ar & move.previous.bytes;
      ar & move.seat;
      ar & move.state.bytes;
      ar & action;
      ar & move.payload;
      if (!ar.failed() && !validAction(action)) {
        return fault(RecordFault::OutOfLimits, "move action " + std::to_string(action));
      }
      move.action = static_cast<Action>(action);
      if (!ar.failed() && listsItsStep(move)) {
        uint8_t n = 0;
        ar & n;
        for (uint8_t k = 0; k < n && !ar.failed() && k <= limit::kMaxPlayers; ++k) {
          MoveHash h;
          ar & h.bytes;
          move.step.push_back(h);
        }
      }
      record = std::move(move);
      break;
    }
    default:
      return fault(RecordFault::UnknownKind, "record kind " + std::to_string(kind));
  }
  if (ar.failed() || !ar.exactEnd()) {
    return fault(RecordFault::Malformed, "a record cut short or followed by bytes");
  }
  if (auto why = outOfLimits(record)) {
    return fault(RecordFault::OutOfLimits, "a record's " + *why + " is outside the format's limits");
  }
  return record;
}

MatchId matchIdOf(std::span<const uint8_t> invitation) {
  return MatchId{labelledHash(label::kMatch, {invitation})};
}

MoveHash moveHashOf(std::span<const uint8_t> move) {
  return MoveHash{labelledHash(label::kMove, {move})};
}

MoveHash stepHashOf(std::span<const MoveHash> moves) {
  if (moves.size() == 1)
    return moves.front();
  Bytes joined;
  for (const MoveHash& m : moves)
    joined.insert(joined.end(), m.bytes.begin(), m.bytes.end());
  return MoveHash{labelledHash(label::kStep, {joined})};
}

Digest acceptanceHashOf(std::span<const uint8_t> acceptance) {
  return labelledHash(label::kAccept, {acceptance});
}

Digest startCommitment(const Digest& secret) {
  return labelledHash(label::kStart, {std::span<const uint8_t>(secret)});
}

} // namespace pp::play
