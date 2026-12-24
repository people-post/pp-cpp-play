#include "play/Carrier.h"
#include "play/InMemory.h"

#include <cstddef>
#include <iterator>
#include <optional>

namespace pp::play {

void exchange(Match& match, Carrier& carrier) {
  (void)exchange(match, carrier, [](std::span<const uint8_t>) { return true; });
}

Roe<void> exchange(Match& match, Carrier& carrier, const Store& store) {
  // A record taken can make the match send another (the start, a move made again): go round until neither side has
  // anything new. A record is new when the match stores it (taken, kept, held, out of step); one it refuses unstored
  // (bad bytes, the wrong person, past the limits, another match) comes back refused every round and is not new; a
  // stored record given again is a duplicate. A round goes on only after one that sent or stored something, and a
  // match stores each record once and sends each of its moves once, so it ends. A move refused for now, too far past
  // the log, is tried again in the round after the log grew.
  for (;;) {
    // Kept before sent (docs/KIT.md): a device that dies after this sends the same again; before it, sent nothing.
    if (match.hasOutbox() && !store(match.keep()))
      return Error("what the match keeps could not be stored: nothing was sent");
    std::vector<Bytes> out = match.takeOutbox();
    std::optional<Taken> refused;
    for (size_t i = 0; i < out.size() && !refused; ++i) {
      const Taken taken = carrier.send(match.id(), out[i]);
      if (taken == Taken::Yes)
        continue;
      // This one and the rest were not taken: back in the outbox, oldest first.
      match.putBack(std::vector<Bytes>(std::make_move_iterator(out.begin() + static_cast<std::ptrdiff_t>(i)),
                                       std::make_move_iterator(out.end())));
      // Not now: they stay for the next exchange (PL017 C4). Never: the carrier's bound for this person in this match
      // (PL017 C7); they leave the match, which makes nothing more.
      if (taken == Taken::Never)
        match.bar();
      refused = taken;
    }
    if (refused) {
      // The carrier's records still come in: the match waits on the others, and they may end it.
      for (const Carried& c : carrier.kept(match.id()))
        (void)match.receive(c.from, c.record);
      return Error(*refused == Taken::NotNow ? "the carrier did not take a record now: the rest stays in the outbox"
                                             : "the carrier takes no more records of this person in this match");
    }
    bool fresh = false;
    for (const Carried& c : carrier.kept(match.id())) {
      switch (match.receive(c.from, c.record)) {
        case Receipt::Taken:
        case Receipt::Kept:
        case Receipt::Held:
        case Receipt::OutOfStep:
          fresh = true;
          break;
        case Receipt::Duplicate:
        case Receipt::Refused:
        case Receipt::OtherMatch:
          break;
      }
    }
    if (out.empty() && !fresh)
      return match.barred() ? Roe<void>(Error("the carrier takes no more records of this person in this match"))
                            : Roe<void>{};
  }
}

std::vector<PlayerId> Carrier::pastBound(const MatchId&) const {
  return {};
}

class InMemoryTable::Seat final : public Carrier {
public:
  Seat(InMemoryTable& table, PlayerId person) : table_(table), person_(std::move(person)) {}
  Taken send(const MatchId& match, Bytes record) override {
    // At most limit::kPerPerson different records of one person in one match (PL017 C7), counted without reading them.
    auto& kept = table_.kept_[match];
    size_t mine = 0;
    for (const Carried& c : kept) {
      if (c.from == person_) {
        if (c.record == record)
          return Taken::Yes;
        ++mine;
      }
    }
    if (mine >= limit::kPerPerson) {
      table_.past_[match].insert(person_);
      return Taken::Never;
    }
    kept.push_back(Carried{person_, std::move(record)});
    return Taken::Yes;
  }
  std::vector<Carried> kept(const MatchId& match) const override {
    const auto it = table_.kept_.find(match);
    return it == table_.kept_.end() ? std::vector<Carried>{} : it->second;
  }
  std::vector<PlayerId> pastBound(const MatchId& match) const override {
    const auto it = table_.past_.find(match);
    return it == table_.past_.end() ? std::vector<PlayerId>{}
                                    : std::vector<PlayerId>(it->second.begin(), it->second.end());
  }

private:
  InMemoryTable& table_;
  PlayerId person_;
};

std::unique_ptr<Carrier> InMemoryTable::carrierFor(PlayerId person) {
  return std::make_unique<Seat>(*this, std::move(person));
}

} // namespace pp::play
