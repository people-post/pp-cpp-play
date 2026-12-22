#include "play/Carrier.h"
#include "play/InMemory.h"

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
    for (Bytes& record : out) {
      carrier.send(match.id(), std::move(record));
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
      return {};
  }
}

class InMemoryTable::Seat final : public Carrier {
public:
  Seat(InMemoryTable& table, PlayerId person) : table_(table), person_(std::move(person)) {}
  void send(const MatchId& match, Bytes record) override {
    table_.kept_[match].push_back(Carried{person_, std::move(record)});
  }
  std::vector<Carried> kept(const MatchId& match) const override {
    const auto it = table_.kept_.find(match);
    return it == table_.kept_.end() ? std::vector<Carried>{} : it->second;
  }

private:
  InMemoryTable& table_;
  PlayerId person_;
};

std::unique_ptr<Carrier> InMemoryTable::carrierFor(PlayerId person) {
  return std::make_unique<Seat>(*this, std::move(person));
}

} // namespace pp::play
