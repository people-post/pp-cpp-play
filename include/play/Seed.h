#pragma once

// The person's seed and the secrets derived from it (pp-specs programs/play PL010; docs/FORMAT.md § Secrets).

#include "play/Hash.h"
#include "play/Record.h"

#include <array>
#include <cstdint>
#include <span>

namespace pp::play {

/** 32 secret bytes, the same on every device of the person. A product derives it from the account's own key material
 *  under a label used for play alone, so it never equals or reveals a key used for anything else, and nothing new is
 *  stored or carried between devices. A match holds it in memory while it is open; the kit never stores it, sends it,
 *  or puts it in what a device keeps (`Match::keep`). */
struct Seed {
  std::array<uint8_t, 32> bytes{};
};

/** What a derived secret is for: the byte after the label (docs/FORMAT.md § Secrets). */
enum class Purpose : uint8_t {
  Start = 0,      // the inviter's start secret
  Acceptance = 1, // an acceptance's secret
  Exchange = 2,   // a seat's secret in a commit-and-reveal exchange
};

/** The inviter's start secret, from the invitation's nonce. */
Digest startSecret(const Seed& seed, const Digest& nonce);
/** An acceptance's secret, from the match and the accepting seat. */
Digest acceptanceSecret(const Seed& seed, const MatchId& match, Seat seat);
/** A seat's secret in an exchange: from the match, the index where the exchange began, the hash of the move just before
 *  that index, the seat, and the sealed choice (empty for chance). */
Digest exchangeSecret(const Seed& seed, const MatchId& match, uint64_t exchange, const MoveHash& previous, Seat seat,
                      std::span<const uint8_t> choice);

} // namespace pp::play
