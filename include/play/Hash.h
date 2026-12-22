#pragma once

// The hashes a match is held together by (docs/FORMAT.md): SHA-256 under a label, over bytes as they travel.

#include <array>
#include <compare>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string_view>

namespace pp::play {

using Digest = std::array<uint8_t, 32>;

/** A match: the hash of its invitation as it travelled. */
struct MatchId {
  Digest bytes{};
  auto operator<=>(const MatchId&) const = default;
};

/** A move: the hash of the move as it travelled. */
struct MoveHash {
  Digest bytes{};
  auto operator<=>(const MoveHash&) const = default;
};

/** A state, as the game encodes it, at a place in the log. */
struct StateHash {
  Digest bytes{};
  auto operator<=>(const StateHash&) const = default;
};

/** SHA-256 of `label` (its ASCII bytes, no length) followed by each part, in order. */
Digest labelledHash(std::string_view label, std::initializer_list<std::span<const uint8_t>> parts);

/** The labels (docs/FORMAT.md). A label is part of the bytes: changing one is a new format version. */
namespace label {
inline constexpr std::string_view kMatch = "pp-play-match-v1";
inline constexpr std::string_view kMove = "pp-play-move-v1";
inline constexpr std::string_view kStep = "pp-play-step-v1";
inline constexpr std::string_view kAccept = "pp-play-accept-v1";
inline constexpr std::string_view kState = "pp-play-state-v1";
inline constexpr std::string_view kStart = "pp-play-start-v1";
inline constexpr std::string_view kCommit = "pp-play-commit-v1";
inline constexpr std::string_view kChance = "pp-play-chance-v1";
// Not a SHA-256 label: the first bytes of every secret derived from a seed, under HMAC-SHA-256 (play/Seed.h).
inline constexpr std::string_view kDerive = "pp-play-derive-v1";
} // namespace label

} // namespace pp::play
