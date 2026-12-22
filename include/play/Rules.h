#pragma once

// A game, as the kit plays it (pp-specs programs/play PL006; docs/KIT.md § Turns): pure functions over the game's own
// encoding of its state. They use no clock, no input or output, no randomness of their own, no floating point, and
// nothing whose result depends on the machine or the build (an unordered container's order, an address, memory
// never set, arithmetic that overflows): every player computes the same state from the same log.

#include "common/Error.h"
#include "play/Hash.h"
#include "play/Record.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace pp::play {

enum class TurnKind : uint8_t {
  Open,   // one of the seats plays a move
  Sealed, // every seat commits to a choice, then reveals it; the choices are played in seat order
  Chance, // every seat commits to a secret, then reveals it; the value goes to Rules::chance
};

/** Who may move now, and how. No seats: the game has ended (Rules::outcome says how). */
struct Turn {
  TurnKind kind = TurnKind::Open;
  std::vector<Seat> seats;
  bool operator==(const Turn&) const = default;
};

/** How a match ended. */
struct Outcome {
  enum class Kind : uint8_t {
    Won,    // `seats` won
    Drawn,  // no one won (by the rules, or agreed)
    GaveUp, // `seats` holds the one that gave up
  };
  Kind kind = Kind::Drawn;
  std::vector<Seat> seats;
  bool operator==(const Outcome&) const = default;
};

class Rules {
public:
  virtual ~Rules() = default;

  /** The game's id and rules version, as an invitation names them. */
  virtual std::string_view game() const = 0;
  virtual uint32_t version() const = 0;
  /** The most bytes a state's encoding may take. */
  virtual size_t maxStateBytes() const = 0;

  /** The first state, from the number of players, the invitation's options and who starts (a 32-byte value no seat
   *  chose). An error when the options are not the game's. */
  virtual Roe<Bytes> start(size_t players, std::span<const uint8_t> options, const Digest& chance) const = 0;
  /** Who may move in `state`, and how. */
  virtual Turn turn(std::span<const uint8_t> state) const = 0;
  /** The state after `seat` plays `move`, or an error when the rules refuse it. In a sealed turn, each seat's choice,
   *  in seat order: a choice that was allowed when the turn began must be allowed in that order too. */
  virtual Roe<Bytes> play(std::span<const uint8_t> state, Seat seat, std::span<const uint8_t> move) const = 0;
  /** The state after a chance turn's value. Only a game with chance turns overrides it. */
  virtual Roe<Bytes> chance(std::span<const uint8_t> state, const Digest& value) const;
  /** How the game ended in `state`, or nothing while it goes on. */
  virtual std::optional<Outcome> outcome(std::span<const uint8_t> state) const = 0;

  /** The moves `seat` may play in `state`, when the game can list them (a hint, a computer player); empty when it
   *  cannot. */
  virtual std::vector<Bytes> moves(std::span<const uint8_t> state, Seat seat) const;
};

/** The bytes of the secrets this device commits to (docs/KIT.md): a port the product binds to a source of random
 *  bytes fit for secrets. The kit never asks the system itself. */
class RandomSource {
public:
  virtual ~RandomSource() = default;
  virtual void fill(std::span<uint8_t> out) = 0;
};

} // namespace pp::play
