#pragma once

// The carrier (pp-specs programs/play PL004; docs/KIT.md): the port through which a match's records reach its
// players. It sends this device's records to the match's players and keeps them; it gives back every record of a
// match it keeps, with the person who sent each. It promises no order and may give a record more than once: a match
// orders its moves itself. A product binds it (a conversation); a list in memory is one too (play/InMemory.h).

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

class Carrier {
public:
  virtual ~Carrier() = default;
  /** Sends a record of `match` from this device's person to the match's players, and keeps it. */
  virtual void send(const MatchId& match, Bytes record) = 0;
  /** Every record of `match` kept, with the person who sent each, in any order. */
  virtual std::vector<Carried> kept(const MatchId& match) const = 0;
};

/** The product's store for what a device keeps (docs/KIT.md § What a product keeps): given `Match::keep`'s bytes, it
 *  keeps them on this device, and answers whether it did. */
using Store = std::function<bool(std::span<const uint8_t> kept)>;

/** Hands `match`'s outbox to `carrier`, and every record it keeps to `match`, until neither has anything new. Before
 *  every round that sends, `store` is given the kept bytes: nothing leaves the outbox before they are stored. When
 *  the store fails, nothing more is sent: the outbox stays for the next exchange, and the error says so. */
Roe<void> exchange(Match& match, Carrier& carrier, const Store& store);

/** The same for a match nobody resumes (a list in memory, a test): nothing is stored. */
void exchange(Match& match, Carrier& carrier);

} // namespace pp::play
