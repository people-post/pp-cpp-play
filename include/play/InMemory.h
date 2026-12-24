#pragma once

// A carrier that is a list in memory (pp-specs programs/play PL004): every record sent to it is kept, for every person
// at the same table, up to the bound of PL017 C7: a record already kept is taken again as it is, and past
// limit::kPerPerson different records of one person in one match it answers "never". Two people at one screen, or a
// person against the machine (play/Computer.h), need no network.

#include "play/Carrier.h"

#include <map>
#include <memory>
#include <set>
#include <vector>

namespace pp::play {

class InMemoryTable final {
public:
  /** The carrier through which `person` sends; every person at the table sees every record kept. */
  std::unique_ptr<Carrier> carrierFor(PlayerId person);

private:
  class Seat;
  std::map<MatchId, std::vector<Carried>> kept_;
  std::map<MatchId, std::set<PlayerId>> past_;
};

} // namespace pp::play
