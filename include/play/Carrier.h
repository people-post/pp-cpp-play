#pragma once

// The carrier (pp-specs programs/play PL004; docs/KIT.md): the port through which a match's records reach its
// players. It sends this device's records to the match's players and keeps them; it gives back every record of a
// match it keeps, with the person who sent each. It promises no order and may give a record more than once: a match
// orders its moves itself. A product binds it (a conversation); a list in memory is one too (play/InMemory.h). What it
// owes the kit, each requirement with the case that breaks it, is pp-specs PL017 (C1 to C7).

#include "play/Hash.h"
#include "play/Match.h"
#include "play/Record.h"

#include <functional>
#include <span>
#include <vector>

namespace pp::play {

struct Carried {
  PlayerId from;
  Bytes record;
};

/** What the carrier did with a record handed to it (pp-specs PL017 C4, C7). */
enum class Taken : uint8_t {
  Yes,    // taken: the carrier's to deliver and to give back, on this device too, through a restart
  NotNow, // not taken now (a store full or locked): it stays in the match's outbox for the next exchange
  Never,  // never: the carrier holds the most records it takes from this person in this match (limit::kPerPerson)
};

class Carrier {
public:
  virtual ~Carrier() = default;
  /** Sends a record of `match` from this device's person to the match's players, and keeps it; whether it took it.
   *  The match's id travels beside the record: the carrier never reads the record (PL017 C6). A record it already
   *  keeps is answered Yes, past the bound too: the others hold it, so the match must not drop it. */
  [[nodiscard]] virtual Taken send(const MatchId& match, Bytes record) = 0;
  /** Every record of `match` kept, with the person who sent each, in any order. */
  virtual std::vector<Carried> kept(const MatchId& match) const = 0;
  /** The people whose records in `match` the carrier stopped taking at its bound (PL017 C7): the match waits on their
   *  seats as on any seat it does not hear, and this is for the product to show why. None by default. */
  virtual std::vector<PlayerId> pastBound(const MatchId& match) const;
};

/** The product's store for what a device keeps (docs/KIT.md § What a product keeps): given `Match::keep`'s bytes, it
 *  keeps them on this device, and answers whether it did. */
using Store = std::function<bool(std::span<const uint8_t> kept)>;

/** Hands `match`'s outbox to `carrier`, and every record it keeps to `match`, until neither has anything new. Before
 *  every round that sends, `store` is given the kept bytes: nothing leaves the outbox before they are stored. When
 *  the store fails, or the carrier takes a record not now, nothing more is sent: the rest stays in the outbox for the
 *  next exchange, and the error says so. When the carrier will never take one (its bound for this person), the match
 *  makes nothing more (`Match::barred`), the records still to send are dropped, the carrier's records still come in,
 *  and the error says so. */
Roe<void> exchange(Match& match, Carrier& carrier, const Store& store);

/** The same for a match nobody resumes (a list in memory, a test): nothing is stored. */
void exchange(Match& match, Carrier& carrier);

} // namespace pp::play
