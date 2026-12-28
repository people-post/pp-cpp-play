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

/** A move held for the step an ending stopped at (docs/KIT.md § Ending a match): what the rules are handed. */
struct HeldMove {
  Seat seat = 0;
  Action action = Action::Play;
  Bytes payload;
  bool operator==(const HeldMove&) const = default;
};

/** How a match ended. */
struct Outcome {
  enum class Kind : uint8_t {
    Won,    // `seats` won
    Drawn,  // no one won (by the rules, or agreed)
    GaveUp, // `seats` holds the one that gave up, or every seat that doubled in one step (pp-specs PL016, PL018)
    Ended,  // an ending stopped the match (pp-specs PL014), scored by the kit: `seats` holds the seats with no move
            // held for the step it stopped at (none when it stopped after a complete step)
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
   *  chose). An error when the number of players or the options are not the game's, and only then: whether a start
   *  succeeds must not depend on the chance, since a match checks it before anyone moves (docs/KIT.md). */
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

  /** How an ending scores (pp-specs PL014, docs/KIT.md § Ending a match): `state` where the log stops, and when the
   *  step at the ending's index is not complete, the moves held for it, one per seat in seat order, a late one included
   *  once it arrives. Nothing: the kit's default (Outcome::Kind::Ended). Only a game that scores endings overrides it.
   */
  virtual std::optional<Outcome> ending(std::span<const uint8_t> state, std::span<const HeldMove> open) const;
  /** What `seat`'s giving up does (pp-specs PL012): `state` before the give-up, and the moves held for the step it
   *  stood over, as `ending` is handed them. Nothing: the kit's default, the match ends naming the seat
   *  (Outcome::Kind::GaveUp). Not asked when several seats double in one step: the kit names them all. */
  virtual std::optional<Outcome> gaveUp(std::span<const uint8_t> state, Seat seat,
                                        std::span<const HeldMove> open) const;

  /** The moves `seat` may play in `state`, when the game can list them (a hint, a computer player); empty when it
   *  cannot. */
  virtual std::vector<Bytes> moves(std::span<const uint8_t> state, Seat seat) const;
};

} // namespace pp::play
