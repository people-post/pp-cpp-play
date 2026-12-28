#pragma once

// What a carrier carries for a match: an invitation, an acceptance or a move, and their bytes (docs/FORMAT.md).
// Encoding refuses a value outside the format's limits; decoding refuses anything but one whole, well-formed record.

#include "common/Error.h"
#include "play/Hash.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace pp::play {

using Bytes = std::vector<uint8_t>;
using Seat = uint8_t;

/** A person, as the carrier names them (an account): a seat is a person, not a device. */
struct PlayerId {
  std::string value;
  auto operator<=>(const PlayerId&) const = default;
};

inline constexpr uint8_t kFormatVersion = 1;

/** The format's limits (docs/FORMAT.md § Limits). */
namespace limit {
inline constexpr size_t kRecordBytes = 4096;
inline constexpr size_t kGameBytes = 64;
inline constexpr size_t kOptionsBytes = 256;
inline constexpr size_t kMinPlayers = 2;
inline constexpr size_t kMaxPlayers = 8;
inline constexpr size_t kPlayerIdBytes = 128;
inline constexpr size_t kPayloadBytes = 1024;
inline constexpr size_t kSecretBytes = 32;
inline constexpr size_t kSealedBytes = kPayloadBytes - kSecretBytes;
// No longer limits (pp-specs PL018): a match holds every record of a person up to kPerPerson. They stay so that code
// naming them builds, and go at the next major.
inline constexpr uint64_t kAheadOfLog = 64;
inline constexpr size_t kHeldPerSeat = 4;
// What a device keeps to go on (docs/KIT.md § What a product keeps): at most this many sealed choices, move hashes of
// each kind, and records in the outbox; a match makes no move past it until the outbox is taken.
inline constexpr size_t kKeptEntries = 64;
// Commit moves kept for one sealed choice (a commit made again each time it loses its index).
inline constexpr size_t kCommitsPerChoice = 8;
// A match is at most this many indices long: a move at a later index is refused (pp-specs PL017; docs/FORMAT.md
// § Limits).
inline constexpr uint64_t kMatchIndices = 512;
// The indices one seat may take outside the turn without ending the match: a draw offer takes one for itself and one
// for each acceptance it can draw that does not complete the draw (pp-specs PL017, amended 2026-12-24).
inline constexpr uint64_t kAsidePerSeat = 16;
// The steps of the turn a match has at most, the start included: what is left of kMatchIndices once every seat has its
// indices outside the turn and one more for its giving up, so a move that ends a match always has an index. A match
// whose turn has had this many ends there, scored as an ending; every game's rules end it before.
inline constexpr uint64_t kTurnSteps = kMatchIndices - kMaxPlayers * (kAsidePerSeat + 1);
static_assert(kTurnSteps == 376);
// The most records of one person a carrier takes in one match (PL017 C7), and so the most a match holds of one person
// (PL018): about eight records at each index of the longest match. A device makes no more than this of its own.
inline constexpr size_t kPerPerson = 4096;
} // namespace limit

enum class Action : uint8_t {
  Play = 1,
  Commit = 2,
  Reveal = 3,
  GiveUp = 4,
  OfferDraw = 5,
  AcceptDraw = 6,
  End = 7, // an ending: the step open here is not completed (pp-specs PL014); not part of a step
};

struct Invitation {
  std::string game;
  uint32_t rules = 0;
  Bytes options;
  std::vector<PlayerId> players; // in seat order
  Seat inviter = 0;
  Digest start{}; // SHA-256("pp-play-start-v1" ‖ the inviter's start secret)
  Digest nonce{}; // drawn at random: the inviter's start secret is derived from it (play/Seed.h)
  bool operator==(const Invitation&) const = default;
};

struct Acceptance {
  MatchId match;
  Seat seat = 0;
  Digest secret{}; // the accepter's start secret, in the clear (derived from its seed: play/Seed.h)
  bool operator==(const Acceptance&) const = default;
};

struct Move {
  MatchId match;
  uint64_t index = 0;
  MoveHash previous; // the move at index - 1; at index 0, the match's id
  Seat seat = 0;
  StateHash state; // the state the move is made in
  Action action = Action::Play;
  Bytes payload;
  // A reveal after index 0: the hashes of the moves of the step it names, in seat order, whose step hash is
  // `previous` (docs/FORMAT.md § Move). Empty for every other move.
  std::vector<MoveHash> step;
  bool operator==(const Move&) const = default;
};

using Record = std::variant<Invitation, Acceptance, Move>;

/** Why bytes are not a record, or a record has no bytes. */
enum class RecordFault : int32_t {
  TooLarge = 1,  // over the record limit
  Malformed = 2, // cut short, trailing bytes, a value the encoding does not allow
  UnknownVersion = 3,
  UnknownKind = 4,
  OutOfLimits = 5, // a field outside the format's limits
};

/** The record's bytes, or an error (code: a RecordFault) when a field is outside the format's limits. */
Roe<Bytes> encode(const Record& record);

/** The one record `bytes` hold, or an error (code: a RecordFault). */
Roe<Record> decode(std::span<const uint8_t> bytes);

/** The match's id from its invitation's bytes as they travelled. */
MatchId matchIdOf(std::span<const uint8_t> invitation);
/** A move's hash from its bytes as they travelled. */
MoveHash moveHashOf(std::span<const uint8_t> move);
/** A step's hash from its moves' hashes in seat order: the move's own for a step of one (docs/FORMAT.md § Move). */
MoveHash stepHashOf(std::span<const MoveHash> moves);
/** An acceptance's hash from its bytes as they travelled: the move at index 0 names the acceptances it answers by it. */
Digest acceptanceHashOf(std::span<const uint8_t> acceptance);
/** The inviter's start commitment for a secret. */
Digest startCommitment(const Digest& secret);

} // namespace pp::play
