#include "play/Carrier.h"
#include "play/InMemory.h"

namespace pp::play {

void exchange(Match& match, Carrier& carrier) {
  // A record taken can make the match send another (the start, a move made again): go round until neither side has
  // anything new. Each round either sends or takes something not seen before, so it ends.
  for (;;) {
    std::vector<Bytes> out = match.takeOutbox();
    for (Bytes& record : out) {
      carrier.send(match.id(), std::move(record));
    }
    bool fresh = false;
    for (const Carried& c : carrier.kept(match.id())) {
      if (match.receive(c.from, c.record) != Receipt::Duplicate)
        fresh = true;
    }
    if (out.empty() && !fresh)
      return;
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
