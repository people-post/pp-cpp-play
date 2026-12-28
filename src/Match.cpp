#include "play/Match.h"

#include <algorithm>
#include <bit>

namespace pp::play {
namespace {

std::span<const uint8_t> view(const Digest& d) {
  return {d.data(), d.size()};
}

std::array<uint8_t, 8> be64(uint64_t v) {
  std::array<uint8_t, 8> out{};
  for (int i = 7; i >= 0; --i) {
    out[static_cast<size_t>(i)] = static_cast<uint8_t>(v);
    v >>= 8;
  }
  return out;
}

Digest commitmentOf(const MatchId& match, uint64_t exchange, Seat seat, const Digest& secret,
                    std::span<const uint8_t> choice) {
  const auto ex = be64(exchange);
  const uint8_t s = seat;
  return labelledHash(label::kCommit, {view(match.bytes), ex, std::span(&s, 1), view(secret), choice});
}

Digest chanceOf(const MatchId& match, uint64_t exchange, const std::vector<Digest>& secrets) {
  const auto ex = be64(exchange);
  Bytes joined;
  for (const Digest& s : secrets) {
    joined.insert(joined.end(), s.begin(), s.end());
  }
  return labelledHash(label::kChance, {view(match.bytes), ex, joined});
}

Digest digestFrom(std::span<const uint8_t> bytes) {
  Digest d{};
  std::copy_n(bytes.begin(), d.size(), d.begin());
  return d;
}

uint8_t bit(Seat seat) {
  return static_cast<uint8_t>(1u << seat);
}

bool contains(const std::vector<Seat>& seats, Seat seat) {
  return std::find(seats.begin(), seats.end(), seat) != seats.end();
}

// A move the turn asks for, which makes up a step with the other seats' (docs/KIT.md § The log); every other move is a
// step of one.
bool ofTheTurn(Action a) {
  return a == Action::Play || a == Action::Commit || a == Action::Reveal;
}

// The indices a draw offer of a match of `players` takes outside the turn: its own, and one for each acceptance it can
// draw that does not complete the draw (pp-specs PL017, amended 2026-12-24).
uint64_t offerCost(size_t players) {
  return players - 1;
}

} // namespace

Roe<Bytes> Rules::chance(std::span<const uint8_t>, const Digest&) const {
  return Error("the game has no chance turns");
}

std::vector<Bytes> Rules::moves(std::span<const uint8_t>, Seat) const {
  return {};
}

std::optional<Outcome> Rules::ending(std::span<const uint8_t>, std::span<const HeldMove>) const {
  return std::nullopt;
}

std::optional<Outcome> Rules::gaveUp(std::span<const uint8_t>, Seat, std::span<const HeldMove>) const {
  return std::nullopt;
}

Match::Match(std::shared_ptr<const Rules> rules, Invitation invitation, MatchId id, PlayerId self, const Seed& seed)
    : rules_(std::move(rules)),
      invitation_(std::move(invitation)),
      id_(id),
      seed_(seed),
      selfId_(std::move(self)),
      positions_(1),
      root_(std::make_unique<Node>()) {
  for (size_t i = 0; i < invitation_.players.size(); ++i) {
    if (invitation_.players[i] == selfId_) {
      self_ = static_cast<Seat>(i);
    }
  }
}

Roe<Match> Match::invite(std::shared_ptr<const Rules> rules, std::vector<PlayerId> players, PlayerId self,
                         Bytes options, const Seed& seed, RandomSource& random) {
  const auto at = std::find(players.begin(), players.end(), self);
  if (!rules || at == players.end()) {
    return Error("the inviter must be one of the players");
  }
  if (auto first = rules->start(players.size(), options, Digest{}); !first) {
    return first.error();
  }
  Invitation inv;
  random.fill(inv.nonce);
  inv.game = std::string(rules->game());
  inv.rules = rules->version();
  inv.options = std::move(options);
  inv.players = std::move(players);
  inv.inviter = static_cast<Seat>(at - inv.players.begin());
  inv.start = startCommitment(startSecret(seed, inv.nonce));
  auto bytes = encode(inv);
  if (!bytes) {
    return bytes.error();
  }
  Match m(std::move(rules), inv, matchIdOf(*bytes), std::move(self), seed);
  m.outbox_.push_back(std::move(*bytes));
  return m;
}

Roe<Match> Match::open(std::span<const uint8_t> invitation, const PlayerId& from, std::shared_ptr<const Rules> rules,
                       PlayerId self, const Seed& seed) {
  auto record = decode(invitation);
  if (!record) {
    return record.error();
  }
  const auto* inv = std::get_if<Invitation>(&*record);
  if (!inv) {
    return Error("not an invitation");
  }
  if (inv->players[inv->inviter] != from) {
    return Error("an invitation not from its inviter");
  }
  if (!rules || inv->game != rules->game() || inv->rules != rules->version()) {
    return Error("not these rules: the invitation names " + inv->game + " version " + std::to_string(inv->rules));
  }
  if (std::find(inv->players.begin(), inv->players.end(), self) == inv->players.end()) {
    return Error("this device's player is not one of the match's");
  }
  if (auto first = rules->start(inv->players.size(), inv->options, Digest{}); !first) {
    return first.error();
  }
  return Match(std::move(rules), *inv, matchIdOf(invitation), std::move(self), seed);
}

StateHash Match::stateHash(uint64_t index, const Position& at) const {
  const auto i = be64(index);
  return StateHash{labelledHash(label::kState, {i, at.state})};
}

Turn Match::turnAt(const Position& at) const {
  if (at.outcome || at.state.empty()) {
    return {};
  }
  return rules_->turn(at.state);
}

Turn Match::turn() const {
  return started() ? turnAt(position_) : Turn{};
}

Due Match::due() const {
  if (barred_ && !position_.outcome)
    return Due::Barred;
  if (!started()) {
    if (self_ == invitation_.inviter)
      return startCommitment(ownStartSecret()) == invitation_.start ? Due::Nothing : Due::Stuck;
    return !acceptances_.contains(self_) ? Due::Accept : Due::Nothing;
  }
  const Turn t = turn();
  if (position_.outcome || std::find(t.seats.begin(), t.seats.end(), self_) == t.seats.end() || movedInOpenStep(self_))
    return Due::Nothing;
  if (t.kind == TurnKind::Open)
    return Due::Play;
  const Exchange* ex = position_.exchange ? &*position_.exchange : nullptr;
  if (!ex)
    return t.kind == TurnKind::Chance && !seedIsTheSeats() ? Due::Stuck : Due::Commit;
  if (!ex->commitments.contains(self_) || ex->revealed.contains(self_))
    return Due::Nothing;
  if (revealedOnAnotherStep())
    return Due::Stuck;
  if (revealPayload())
    return Due::Reveal;
  // Chance: any device of the person opens its commitment, unless the seed changed. A sealed choice: only the device
  // that made it, which is stuck only if its seed no longer opens it; another device waits for that one.
  return t.kind == TurnKind::Chance || madeTheCommitHere() ? Due::Stuck : Due::Nothing;
}

const Acceptance* Match::acceptanceFor(Seat seat, const Digest& hash) const {
  const auto bySeat = acceptances_.find(seat);
  if (bySeat == acceptances_.end()) {
    return nullptr;
  }
  const auto it = bySeat->second.find(hash);
  return it == bySeat->second.end() ? nullptr : &it->second;
}

Match::Fit Match::fits(const Held& m, uint64_t index, const Position& at) const {
  const Move& mv = m.move;
  const size_t players = invitation_.players.size();
  if (at.outcome || mv.seat >= players || !m.senders.contains(invitation_.players[mv.seat])) {
    return Fit::No;
  }
  // Is what it does allowed here?
  bool allowed = false;
  if (index == 0) {
    // The inviter's start: its secret, then the acceptance it answers of each other seat, in seat order.
    if (mv.seat == invitation_.inviter && mv.action == Action::Reveal && mv.payload.size() == 32 * players) {
      allowed = startCommitment(digestFrom(mv.payload)) == invitation_.start;
      size_t at32 = 32;
      for (Seat s = 0; allowed && s < players; ++s) {
        if (s == invitation_.inviter)
          continue;
        allowed = acceptanceFor(s, digestFrom(std::span(mv.payload).subspan(at32, 32))) != nullptr;
        at32 += 32;
      }
    }
  } else {
    const Turn turn = turnAt(at);
    switch (mv.action) {
      case Action::GiveUp:
        allowed = true;
        break;
      case Action::End:
        // One seat alone never ends a match: a match of two ends by giving up or a draw agreed (pp-specs PL014).
        allowed = players > 2;
        break;
      case Action::OfferDraw:
        allowed = !at.drawOffer && at.asideOf(mv.seat) + offerCost(players) <= limit::kAsidePerSeat;
        break;
      case Action::AcceptDraw:
        allowed = at.drawOffer && *at.drawOffer != mv.seat && !at.drawAccepted.contains(mv.seat);
        break;
      case Action::Play:
        allowed = turn.kind == TurnKind::Open && contains(turn.seats, mv.seat) &&
                  static_cast<bool>(rules_->play(at.state, mv.seat, mv.payload));
        break;
      case Action::Commit:
        // The step of commitments: every seat named commits in one step, before any reveals.
        allowed =
            turn.kind != TurnKind::Open && contains(turn.seats, mv.seat) && !at.exchange && mv.payload.size() == 32;
        break;
      case Action::Reveal: {
        if (turn.kind == TurnKind::Open || !contains(turn.seats, mv.seat) || !at.exchange ||
            at.exchange->commitments.size() != turn.seats.size() || at.exchange->revealed.contains(mv.seat)) {
          break;
        }
        const Digest secret = digestFrom(mv.payload);
        const auto choice = std::span(mv.payload).subspan(32);
        if (commitmentOf(id_, at.exchange->begun, mv.seat, secret, choice) != at.exchange->commitments.at(mv.seat)) {
          break;
        }
        allowed =
            turn.kind == TurnKind::Chance ? choice.empty() : static_cast<bool>(rules_->play(at.state, mv.seat, choice));
        break;
      }
    }
  }
  if (!allowed) {
    return Fit::No;
  }
  return mv.state == stateHash(index, at) ? Fit::Yes : Fit::OutOfStep;
}

Match::Position Match::apply(const Held& m, const Position& at, const Position& base) const {
  const Move& mv = m.move;
  Position next = at;
  if (mv.index == 0) {
    // Who starts: every seat's start secret, in seat order.
    std::vector<Digest> secrets;
    size_t at32 = 32;
    for (Seat s = 0; s < invitation_.players.size(); ++s) {
      if (s == invitation_.inviter) {
        secrets.push_back(digestFrom(mv.payload));
      } else {
        secrets.push_back(acceptanceFor(s, digestFrom(std::span(mv.payload).subspan(at32, 32)))->secret);
        at32 += 32;
      }
    }
    auto first = rules_->start(invitation_.players.size(), invitation_.options, chanceOf(id_, 0, secrets));
    // invite() and open() checked that the game takes the players and options; a game whose start fails for this
    // chance alone breaks Rules::start's contract, and the match ends drawn there rather than hold no state.
    next.state = first ? std::move(*first) : Bytes{};
    if (!first) {
      next.outcome = Outcome{Outcome::Kind::Drawn, {}};
    }
  } else {
    switch (mv.action) {
      case Action::GiveUp:
        next.outcome = Outcome{Outcome::Kind::GaveUp, {mv.seat}};
        return next;
      case Action::End:
        return next; // never part of a step: an ending stops the log (stopAtEnding)
      case Action::OfferDraw:
        next.drawOffer = mv.seat;
        next.drawAccepted.clear();
        next.aside[mv.seat] += offerCost(invitation_.players.size());
        return next;
      case Action::AcceptDraw:
        next.drawAccepted.insert(mv.seat);
        if (next.drawAccepted.size() + 1 == invitation_.players.size()) {
          next.outcome = Outcome{Outcome::Kind::Drawn, {}};
        }
        return next;
      case Action::Play: {
        // In seat order within the step: a move allowed when the step began must be allowed in that order too
        // (Rules::play); one that is not leaves the state as it was.
        auto after = rules_->play(at.state, mv.seat, mv.payload);
        if (after)
          next.state = std::move(*after);
        break;
      }
      case Action::Commit:
        if (!next.exchange) {
          next.exchange = Exchange{mv.index, {}, {}};
        }
        next.exchange->commitments[mv.seat] = digestFrom(mv.payload);
        break;
      case Action::Reveal: {
        next.exchange->revealed[mv.seat] = {digestFrom(mv.payload), Bytes(mv.payload.begin() + 32, mv.payload.end())};
        const Turn turn = turnAt(base);
        if (next.exchange->revealed.size() == turn.seats.size()) {
          // Every seat revealed: the exchange is done.
          if (turn.kind == TurnKind::Chance) {
            std::vector<Digest> secrets;
            for (const auto& [seat, sc] : next.exchange->revealed)
              secrets.push_back(sc.first);
            auto after = rules_->chance(next.state, chanceOf(id_, next.exchange->begun, secrets));
            if (after)
              next.state = std::move(*after);
          } else {
            for (const auto& [seat, sc] : next.exchange->revealed) {
              auto after = rules_->play(next.state, seat, sc.second);
              if (after)
                next.state = std::move(*after);
            }
          }
          next.exchange.reset();
        }
        break;
      }
    }
    // Playing on declines a draw offer.
    next.drawOffer.reset();
    next.drawAccepted.clear();
  }
  return next;
}

Match::Position Match::applyStep(const Candidate& step, const Position& at) const {
  ++stepsApplied_;
  Position next = at;
  for (const Held* m : step.moves)
    next = apply(*m, next, at);
  if (!next.outcome && !next.state.empty()) {
    next.outcome = rules_->outcome(next.state);
  }
  // An open turn names one seat: what several open moves of one seat in one step mean is not decided (pp-specs PL018),
  // so a turn that names more ends the match drawn there, as a start the rules refuse does.
  if (!next.outcome && !next.state.empty()) {
    const Turn turn = rules_->turn(next.state);
    if (turn.kind == TurnKind::Open && turn.seats.size() > 1)
      next.outcome = Outcome{Outcome::Kind::Drawn, {}};
  }
  // The turn has at most limit::kTurnSteps steps, the start included: there the match ends, scored as an ending with no
  // step open (pp-specs PL017, amended 2026-12-24). Every game's rules end it before.
  if (ofTheTurn(step.moves.front()->move.action) && ++next.turnSteps >= limit::kTurnSteps && !next.outcome)
    next.outcome = rules_->ending(next.state, {}).value_or(Outcome{Outcome::Kind::Ended, {}});
  return next;
}

bool Match::movedInOpenStep(Seat seat) const {
  // A move of the turn held after the log's last step, fitting there (Node::turnMoves).
  if (logNodes_.empty() || position_.outcome)
    return false;
  const auto it = logNodes_.back()->turnMoves.find(seat);
  return it != logNodes_.back()->turnMoves.end() && !it->second.empty();
}

bool Match::onLog(const MoveHash& move) const {
  for (const Step& step : log_)
    if (std::find(step.moves.begin(), step.moves.end(), move) != step.moves.end())
      return true;
  return false;
}

Match::Back Match::previousOfStep(uint64_t index, const MoveHash& step, MoveHash* out) const {
  const auto bucket = moves_.find(index);
  if (bucket == moves_.end())
    return Back::NotHeld;
  if (const auto it = bucket->second.find(step); it != bucket->second.end()) {
    *out = it->second.move.previous; // a step of one: the move itself
    return Back::Found;
  }
  // A step of more: its moves all name the same step before, so where the turn's moves held here name one, it is
  // that one. Where they name several, the moves held do not tell which.
  const auto named = turnNaming_.find(index);
  if (named == turnNaming_.end() || named->second.empty())
    return Back::NotHeld;
  if (named->second.size() > 1)
    return Back::Unclear;
  *out = *named->second.begin();
  return Back::Found;
}

Match::Node* Match::nodeNamed(uint64_t index, const MoveHash& previous) {
  if (index == 0)
    return previous == MoveHash{id_.bytes} ? root_.get() : nullptr;
  const auto it = nodes_.find({index - 1, previous});
  return it == nodes_.end() ? nullptr : &it->second;
}

void Match::place(const MoveHash& hash, const Held& m) {
  if (Node* p = nodeNamed(m.move.index, m.move.previous))
    judge(*p, hash, m);
  // A reveal opens a commitment of its seat: where that commitment is held and fits, it can be in a step of
  // commitments; and the step the reveal names is formed if it was tried, whatever the reveal opens (pp-specs PL018).
  if (m.move.action == Action::Reveal && m.move.index >= 2 && m.move.payload.size() >= limit::kSecretBytes) {
    const uint64_t c = m.move.index - 1;
    const Digest opens = commitmentOf(id_, c, m.move.seat, digestFrom(m.move.payload),
                                      std::span(m.move.payload).subspan(limit::kSecretBytes));
    // Only the first reveal of a commitment opens it: the commitments held after are opened as they are judged.
    const bool first = revealsOpening_.at({m.move.index, m.move.seat, opens}).size() == 1;
    if (const auto held = commitmentsAt_.find({c, opens}); first && held != commitmentsAt_.end()) {
      for (const MoveHash& h : held->second) {
        const Move& commit = moves_.at(c).at(h).move;
        Node* p = commit.seat == m.move.seat ? nodeNamed(c, commit.previous) : nullptr;
        if (!p)
          continue;
        const auto by = p->commitsBy.find({commit.seat, opens});
        if (by == p->commitsBy.end() || !by->second.contains(h))
          continue;
        openCommit(*p, commit.seat, h);
        dirty(p);
      }
    }
    if (const auto t = tried_.find({c, m.move.previous}); t != tried_.end()) {
      Node* p = nodeNamed(c, moves_.at(c).at(t->second).move.previous);
      if (p && !p->ambiguous && p->tuples.contains(m.move.previous)) {
        formNamed(*p, m.move.previous);
        dirty(p);
      }
    }
  }
  flush();
}

void Match::judge(Node& p, const MoveHash& hash, const Held& m) {
  dirty(&p);
  const uint64_t i = childIndex(p);
  const Move& mv = m.move;
  const Fit fit = fits(m, i, p.after);
  if (mv.action == Action::End) {
    // Not a step: an ending at the next index, judged after the step it names (pp-specs PL014).
    if (fit == Fit::Yes)
      p.enders = static_cast<uint8_t>(p.enders | bit(mv.seat));
    return;
  }
  if (fit == Fit::OutOfStep && (!p.outOfStep || hash < *p.outOfStep))
    p.outOfStep = hash;
  if (fit != Fit::Yes)
    return;
  if (mv.action == Action::Commit) {
    uint8_t& n = p.commitments[mv.seat];
    n = static_cast<uint8_t>(std::min(n + 1, 2));
  }
  // Each move outside the turn is a step of one, and so is a move of a turn that names one seat; a turn of several
  // seats makes steps of one move of each (formLowest, openCommit).
  if (i == 0 || !ofTheTurn(mv.action)) {
    addChild(p, Candidate{{&m}, {hash}, hash});
    return;
  }
  p.turnMoves[mv.seat].insert(hash);
  if (turnAt(p.after).seats.size() == 1) {
    addChild(p, Candidate{{&m}, {hash}, hash});
    return;
  }
  if (mv.action == Action::Commit && mv.payload.size() == limit::kSecretBytes) {
    const Digest value = digestFrom(mv.payload);
    p.commitsBy[{mv.seat, value}].insert(hash);
    if (revealsOpening_.contains({i + 1, mv.seat, value}))
      openCommit(p, mv.seat, hash);
  }
  formLowest(p);
}

Match::Candidate Match::candidateOf(uint64_t index, std::vector<MoveHash> hashes) const {
  Candidate c;
  for (const MoveHash& h : hashes)
    c.moves.push_back(&moves_.at(index).at(h));
  c.hash = stepHashOf(hashes);
  c.hashes = std::move(hashes);
  return c;
}

void Match::formLowest(Node& p) {
  // A step of several moves is formed from each seat's lowest-hash move that fits (pp-specs PL018).
  std::vector<Seat> seats = turnAt(p.after).seats;
  if (seats.size() < 2)
    return;
  std::sort(seats.begin(), seats.end());
  std::vector<MoveHash> lowest;
  for (Seat s : seats) {
    const auto it = p.turnMoves.find(s);
    if (it == p.turnMoves.end() || it->second.empty())
      return;
    lowest.push_back(*it->second.begin());
  }
  ++stepsTried_;
  const MoveHash hash = stepHashOf(lowest);
  if (p.lowest == hash)
    return;
  const std::optional<MoveHash> old = p.lowest;
  p.lowest = hash;
  addChild(p, candidateOf(childIndex(p), std::move(lowest)));
  if (old && !p.named.contains(*old) && p.children.contains(*old))
    removeChild(p, *old);
}

void Match::openCommit(Node& p, Seat seat, const MoveHash& hash) {
  // A step of commitments is also formed where a reveal at the next index names it (pp-specs PL018). A reveal names
  // the step by its hash and opens one commitment of its seat, so the step is found among the commitments the reveals
  // open, one of each seat. An honest seat has one there; a seat with more has doubled (PL016). The steps are tried
  // while at most one seat has more than one, each once, as its last commitment is opened: as many as that seat's.
  // Once two seats or more have several, none is formed but the lowest, and their doubles stand.
  if (!p.opened[seat].insert(hash).second)
    return;
  if (p.ambiguous)
    return;
  if (std::count_if(p.opened.begin(), p.opened.end(), [](const auto& o) { return o.second.size() > 1; }) > 1) {
    p.ambiguous = true;
    for (const MoveHash& s : p.named)
      if (s != p.lowest && p.children.contains(s))
        removeChild(p, s);
    p.named.clear();
    p.tuples.clear();
    return;
  }
  std::vector<Seat> seats = turnAt(p.after).seats;
  std::sort(seats.begin(), seats.end());
  std::vector<std::vector<MoveHash>> steps{{}};
  for (Seat s : seats) {
    const auto it = p.opened.find(s);
    if (it == p.opened.end() || it->second.empty())
      return;
    const std::set<MoveHash> pick = s == seat ? std::set<MoveHash>{hash} : it->second;
    std::vector<std::vector<MoveHash>> next;
    for (const std::vector<MoveHash>& step : steps) {
      for (const MoveHash& h : pick) {
        next.push_back(step);
        next.back().push_back(h);
      }
    }
    steps = std::move(next);
  }
  const uint64_t i = childIndex(p);
  for (std::vector<MoveHash>& step : steps) {
    ++stepsTried_;
    const MoveHash h = stepHashOf(step);
    tried_.emplace(std::pair{i, h}, step.front());
    p.tuples.emplace(h, std::move(step));
    if (namedByReveal_.contains({i + 1, h}))
      formNamed(p, h);
  }
}

void Match::formNamed(Node& p, const MoveHash& step) {
  if (p.named.insert(step).second && !p.children.contains(step))
    addChild(p, candidateOf(childIndex(p), p.tuples.at(step)));
}

void Match::addChild(Node& p, Candidate step) {
  if (p.children.contains(step.hash))
    return;
  const uint64_t index = childIndex(p);
  const MoveHash hash = step.hash;
  // A step's hash names the step before it, so a node is under one parent only.
  Node& n = nodes_.try_emplace({index, hash}).first->second;
  n.index = index;
  n.parent = &p;
  uint64_t within = 0;
  for (size_t k = 0; k < step.moves.size(); ++k) {
    n.seats = static_cast<uint8_t>(n.seats | bit(step.moves[k]->move.seat));
    within += k > 0 && step.moves[k]->move.seat != step.moves[k - 1]->move.seat ? 1 : 0;
  }
  // PL011's changes of seat, the change into the step counted with it (pp-specs PL018).
  const bool into = p.parent && step.moves.front()->move.seat != p.step.moves.back()->move.seat;
  n.own = within + (into ? 1 : 0);
  n.after = applyStep(step, p.after);
  n.step = std::move(step);
  p.children.emplace(hash, &n);
  if (const auto above = naming_.find({index + 1, hash}); above != naming_.end())
    for (const MoveHash& h : above->second)
      toJudge_.emplace_back(&n, h);
  dirty(&n);
}

void Match::removeChild(Node& p, const MoveHash& hash) {
  Node* gone = p.children.at(hash);
  if (gone->inParent)
    p.ranked[gone->kind].erase(Rank{gone->rankedWeight, hash, gone});
  p.children.erase(hash);
  std::vector<Node*> todo{gone};
  std::set<const Node*> erased;
  while (!todo.empty()) {
    Node* n = todo.back();
    todo.pop_back();
    for (const auto& [h, child] : n->children)
      todo.push_back(child);
    dirty_.erase({n->index + 1, n->step.hash});
    erased.insert(n);
    nodes_.erase({n->index, n->step.hash});
  }
  std::erase_if(toJudge_, [&](const auto& j) { return erased.contains(j.first); });
  dirty(&p);
}

void Match::read(Node& n) {
  // What the log reads off a step's children (docs/KIT.md § The log, pp-specs PL011, PL014, PL016, PL018): its weight,
  // the child its settled branch goes on to, the seats on that branch, and whether an ending or double stands on it.
  const size_t players = invitation_.players.size();
  const auto all = static_cast<uint8_t>((1u << players) - 1);
  const Rank* top[3] = {};
  uint64_t most = 0;
  for (int k = 0; k < 3; ++k) {
    if (n.ranked[k].empty())
      continue;
    top[k] = &*n.ranked[k].begin();
    most = std::max(most, top[k]->weight);
  }
  n.weight = n.own + most;
  // With an ended child, a child not ended with every seat on its branch stands before it, and the ended ones before
  // the rest; with none, the heaviest, then the lower hash (PL011).
  const Rank* pick = nullptr;
  if (top[kEnded])
    pick = top[kEverySeat] ? top[kEverySeat] : top[kEnded];
  else if (!top[kEverySeat] || !top[kOther])
    pick = top[kEverySeat] ? top[kEverySeat] : top[kOther];
  else
    pick = *top[kOther] < *top[kEverySeat] ? top[kOther] : top[kEverySeat];
  n.best = pick ? pick->node : nullptr;
  const Node* b = n.best;
  // An ending at the next index stands unless every seat has a move on the settled branch above the step there; a
  // double, unless every seat has one above its step of reveals.
  const bool doubled =
      std::any_of(n.commitments.begin(), n.commitments.end(), [](const auto& c) { return c.second > 1; });
  n.endingStands = std::popcount(n.enders) >= 2 && !(b && b->above == all);
  n.doubleStands = doubled && !(b && !b->stops() && b->best && b->best->above == all);
  uint8_t above = 0;
  if (b) {
    above = b->seats;
    if (n.doubleStands && !n.endingStands)
      above = static_cast<uint8_t>(above | (b->best ? b->best->seats : 0));
    else if (!n.stops())
      above = static_cast<uint8_t>(above | b->above);
  }
  n.above = above;
  n.ended = n.stops() || (b && b->ended);
  if (!n.parent)
    return;
  const Kind kind = n.ended ? kEnded : ((n.seats | n.above) == all ? kEverySeat : kOther);
  if (n.inParent && kind == n.kind && n.weight == n.rankedWeight)
    return;
  if (n.inParent)
    n.parent->ranked[n.kind].erase(Rank{n.rankedWeight, n.step.hash, &n});
  n.parent->ranked[kind].insert(Rank{n.weight, n.step.hash, &n});
  n.kind = kind;
  n.rankedWeight = n.weight;
  n.inParent = true;
}

void Match::dirty(Node* n) {
  dirty_.emplace(std::pair{n->parent ? n->index + 1 : 0, n->step.hash}, n);
}

void Match::flush() {
  while (!toJudge_.empty()) {
    const auto [n, h] = toJudge_.back();
    toJudge_.pop_back();
    judge(*n, h, moves_.at(childIndex(*n)).at(h));
  }
  // The deepest first: a node is read after every child of it that changed.
  while (!dirty_.empty()) {
    Node* n = dirty_.begin()->second;
    dirty_.erase(dirty_.begin());
    read(*n);
    if (n->parent)
      dirty(n->parent);
  }
}

void Match::rebuild() {
  nodes_.clear();
  logNodes_.clear();
  log_.clear();
  toJudge_.clear();
  dirty_.clear();
  tried_.clear();
  root_ = std::make_unique<Node>();
  if (const auto start = naming_.find({0, MoveHash{id_.bytes}}); start != naming_.end())
    for (const MoveHash& h : start->second)
      judge(*root_, h, moves_.at(0).at(h));
  dirty(root_.get());
  flush();
  settle();
}

void Match::settle() {
  // The log goes from the start along each step's settled branch; what stands below the first step that changed is
  // the same, positions included.
  if (positions_.empty())
    positions_.emplace_back();
  size_t k = 0;
  const Node* n = root_->best;
  while (n && k < logNodes_.size() && logNodes_[k] == n && log_[k].hash == n->step.hash) {
    n = n->best;
    ++k;
  }
  logNodes_.resize(k);
  log_.resize(k);
  positions_.resize(k + 1);
  for (; n; n = n->best) {
    logNodes_.push_back(const_cast<Node*>(n));
    log_.push_back(Step{n->step.hash, n->step.hashes});
    positions_.push_back(n->after);
  }
  position_ = positions_.back();
  // The first move along the log that fits but for its state hash.
  outOfStep_ = root_->outOfStep;
  for (size_t i = 0; !outOfStep_ && i < logNodes_.size(); ++i)
    outOfStep_ = logNodes_[i]->outOfStep;
  stopAtEnding();
  scoreGiveUp();
}

void Match::stopAtEnding() {
  // The lowest standing ending or double stops the log (pp-specs PL014, PL016, PL018; docs/KIT.md § Ending a match);
  // of a double and an ending at its reveal index, the double.
  stop_.reset();
  stopByEnding_ = false;
  const uint64_t n = log_.size();
  for (uint64_t k = 1; k <= n + 1; ++k) {
    if (k >= 2 && logNodes_[k - 2]->doubleStands && stopAtDouble(k - 1))
      return;
    if (k > n || !logNodes_[k - 1]->endingStands)
      continue;
    if (k < log_.size()) {
      // The step at k is complete: the log stops after it, handing the rules no moves.
      Position at = positions_[k + 1];
      if (!at.outcome)
        at.outcome = rules_->ending(at.state, {}).value_or(Outcome{Outcome::Kind::Ended, {}});
      position_ = std::move(at);
      stop_ = k + 1;
      stopByEnding_ = true;
      return;
    }
    // The step at k is open: the log stops before it, and the rules are handed its moves held.
    Position at = positions_[k];
    const std::vector<HeldMove> hands = heldFor(k);
    std::optional<Outcome> scored = rules_->ending(at.state, hands);
    if (!scored) {
      scored = Outcome{Outcome::Kind::Ended, {}};
      for (Seat s : turnAt(at).seats)
        if (std::none_of(hands.begin(), hands.end(), [&](const HeldMove& h) { return h.seat == s; }))
          scored->seats.push_back(s);
    }
    at.outcome = std::move(scored);
    position_ = std::move(at);
    stop_ = k;
    stopByEnding_ = true;
    return;
  }
}

std::set<Seat> Match::doublers(uint64_t c) const {
  // Seats with two different commitments at c naming the log's step before it, each fitting there.
  if (c == 0 || c > log_.size())
    return {};
  std::set<Seat> out;
  for (const auto& [seat, n] : logNodes_[c - 1]->commitments)
    if (n > 1)
      out.insert(seat);
  return out;
}

bool Match::stopAtDouble(uint64_t c) {
  // pp-specs PL016: two different commitments of one seat for one step of commitments count as that seat's
  // give-up at the reveal index, standing as an ending does (Node::doubleStands, on the step they name). Of seats
  // doubling in one step, every one is named (pp-specs PL018): one seat's give-up is the rules' to score, several
  // seats' the kit's.
  const std::set<Seat> doubled = doublers(c);
  if (doubled.empty())
    return false;
  uint64_t stop;
  std::vector<HeldMove> hands;
  if (c == log_.size()) {
    stop = c; // the step of commitments is open
    for (HeldMove& h : heldFor(c))
      if (!doubled.contains(h.seat))
        hands.push_back(std::move(h));
  } else {
    const uint64_t k = c + 1; // the reveal index
    if (k < log_.size()) {
      stop = k + 1;
    } else {
      stop = k;
      // The others' reveals held at k, whichever step of commitments they name: their commitments are the same bytes.
      // The reveals that open one commitment carry the same secret and choice, so they differ, where they fit, only
      // in the state hash: one is tried, and the others by their state hashes.
      const Position& at = positions_[k];
      if (at.exchange) {
        std::optional<StateHash> expected;
        for (const auto& [s, value] : at.exchange->commitments) {
          const auto reveals = revealsOpening_.find({k, s, value});
          if (doubled.contains(s) || reveals == revealsOpening_.end())
            continue;
          const Held& m = moves_.at(k).at(*reveals->second.begin());
          const Fit fit = fits(m, k, at);
          if (fit == Fit::OutOfStep) {
            if (!expected)
              expected = stateHash(k, at);
            if (!revealStates_.at({k, s, value}).contains(*expected))
              continue;
          } else if (fit != Fit::Yes) {
            continue;
          }
          hands.push_back(HeldMove{s, m.move.action, m.move.payload});
        }
      }
    }
  }
  Position at = positions_[stop];
  if (!at.outcome) {
    std::optional<Outcome> scored;
    if (doubled.size() == 1)
      scored = rules_->gaveUp(at.state, *doubled.begin(), hands);
    at.outcome = scored ? std::move(*scored) : Outcome{Outcome::Kind::GaveUp, {doubled.begin(), doubled.end()}};
  }
  position_ = std::move(at);
  stop_ = stop;
  return true;
}

std::vector<HeldMove> Match::heldFor(uint64_t k) const {
  // The turn's moves held at k after the log's step before it that fit there, one per seat (the lower hash), in seat
  // order.
  if (k == 0 || k > log_.size())
    return {};
  std::vector<HeldMove> out;
  for (const auto& [seat, hashes] : logNodes_[k - 1]->turnMoves) {
    if (hashes.empty())
      continue;
    const Move& m = moves_.at(k).at(*hashes.begin()).move;
    out.push_back(HeldMove{seat, m.action, m.payload});
  }
  return out;
}

void Match::scoreGiveUp() {
  // A give-up that ends the match is scored by the rules (pp-specs PL012), handed what an ending would be: the state
  // before it and the moves held for the step it stood over.
  const uint64_t end = length();
  if (end == 0 || !position_.outcome || position_.outcome->kind != Outcome::Kind::GaveUp)
    return;
  const uint64_t k = end - 1;
  if (log_[k].moves.size() != 1)
    return;
  const Held& m = moves_.at(k).at(log_[k].moves.front());
  if (m.move.action != Action::GiveUp)
    return;
  if (auto scored = rules_->gaveUp(positions_[k].state, m.move.seat, heldFor(k)))
    position_.outcome = std::move(scored);
}

const Match::Held& Match::hold(const MoveHash& hash, Held held) {
  const Move& mv = held.move;
  naming_[{mv.index, mv.previous}].insert(hash);
  if (ofTheTurn(mv.action))
    turnNaming_[mv.index].insert(mv.previous);
  ++movesOf_[mv.seat];
  if (mv.action == Action::Commit && mv.payload.size() == limit::kSecretBytes)
    commitmentsAt_[{mv.index, digestFrom(mv.payload)}].insert(hash);
  if (mv.action == Action::Reveal && mv.index > 0 && mv.payload.size() >= limit::kSecretBytes) {
    namedByReveal_.emplace(mv.index, mv.previous);
    const std::tuple key{mv.index, mv.seat,
                         commitmentOf(id_, mv.index - 1, mv.seat, digestFrom(mv.payload),
                                      std::span(mv.payload).subspan(limit::kSecretBytes))};
    revealsOpening_[key].insert(hash);
    revealStates_[key].insert(mv.state);
  }
  if (mv.index == 0 && mv.action == Action::Reveal)
    for (size_t at = 32; at + 32 <= mv.payload.size(); at += 32)
      startsNaming_[digestFrom(std::span(mv.payload).subspan(at, 32))].insert(hash);
  const uint64_t index = mv.index;
  return moves_[index].emplace(hash, std::move(held)).first->second;
}

Receipt Match::add(const PlayerId& from, Bytes bytes, Move move) {
  const MoveHash hash = moveHashOf(bytes);
  auto& bucket = moves_[move.index];
  if (const auto it = bucket.find(hash); it != bucket.end()) {
    const bool known = it->second.senders.contains(from);
    it->second.senders.insert(from);
    if (known) {
      return Receipt::Duplicate;
    }
  } else {
    place(hash, hold(hash, Held{std::move(bytes), std::move(move), {from}}));
    settle();
  }
  if (onLog(hash)) {
    return Receipt::Taken;
  }
  if (outOfStep_ == hash) {
    return Receipt::OutOfStep;
  }
  // Not on the log. Where the move it follows is on the log, judge it there: it fits (another was picked at its
  // index) or it does not. Where that move is held but not on the log, it is kept with it; where that move has not
  // come yet, it is held.
  const Held& m = bucket.at(hash);
  const uint64_t index = m.move.index;
  const bool firstMove = index == 0 && m.move.previous == MoveHash{id_.bytes};
  // A move of the step open at the head of the log is kept too, until the other seats' moves complete it.
  if (firstMove || (index > 0 && index <= log_.size() && log_[index - 1].hash == m.move.previous)) {
    if (fits(m, index, positionAt(index)) == Fit::Yes)
      return Receipt::Kept;
    // A start that names an acceptance not received yet waits for it.
    return firstMove && awaitsAcceptance(m.move) ? Receipt::Held : Receipt::Refused;
  }
  // Walk back through the moves it follows: reaching the log, it is on a side branch (kept); reaching a move not
  // received yet, it waits for it (held).
  if (index == 0)
    return Receipt::Refused;
  MoveHash previous = m.move.previous;
  for (uint64_t i = index; i > 0; --i) {
    if (i - 1 < log_.size() && log_[i - 1].hash == previous)
      return Receipt::Kept;
    MoveHash before;
    const Back back = previousOfStep(i - 1, previous, &before);
    if (back == Back::NotHeld)
      return Receipt::Held;
    if (back == Back::Unclear)
      return Receipt::Kept;
    previous = before;
  }
  return previous == MoveHash{id_.bytes} ? Receipt::Kept : Receipt::Refused;
}

bool Match::awaitsAcceptance(const Move& start) const {
  const size_t players = invitation_.players.size();
  if (start.seat != invitation_.inviter || start.action != Action::Reveal || start.payload.size() != 32 * players ||
      startCommitment(digestFrom(start.payload)) != invitation_.start) {
    return false;
  }
  size_t at32 = 32;
  for (Seat s = 0; s < players; ++s) {
    if (s == invitation_.inviter)
      continue;
    if (!acceptanceFor(s, digestFrom(std::span(start.payload).subspan(at32, 32))))
      return true;
    at32 += 32;
  }
  return false;
}

Receipt Match::receive(const PlayerId& from, std::span<const uint8_t> bytes) {
  auto record = decode(bytes);
  if (!record) {
    return Receipt::Refused;
  }
  // A record the carrier brings that is still in the outbox (the same bytes another device of the person made, or this
  // device's own after a restart) is carried already: it need not be sent.
  std::erase_if(outbox_, [&](const Bytes& r) { return std::equal(r.begin(), r.end(), bytes.begin(), bytes.end()); });
  if (const auto* acc = std::get_if<Acceptance>(&*record)) {
    if (acc->match != id_)
      return Receipt::OtherMatch;
    if (acc->seat >= invitation_.players.size() || acc->seat == invitation_.inviter ||
        invitation_.players[acc->seat] != from) {
      return Receipt::Refused;
    }
    const Digest hash = acceptanceHashOf(bytes);
    if (acceptanceFor(acc->seat, hash))
      return Receipt::Duplicate;
    if (recordsOf(acc->seat) >= limit::kPerPerson)
      return Receipt::Refused;
    // Held whenever it comes; a start counts only the acceptances it names (docs/KIT.md § Before the first move).
    acceptances_[acc->seat].emplace(hash, *acc);
    startIfReady();
    if (const auto starts = startsNaming_.find(hash); starts != startsNaming_.end()) {
      for (const MoveHash& h : starts->second)
        judge(*root_, h, moves_.at(0).at(h));
      flush();
      settle();
    }
    return Receipt::Taken;
  }
  if (std::holds_alternative<Invitation>(*record)) {
    return matchIdOf(bytes) == id_ ? Receipt::Duplicate : Receipt::OtherMatch;
  }
  auto& move = std::get<Move>(*record);
  if (move.match != id_)
    return Receipt::OtherMatch;
  // Only the seat's own person moves for it, at an index a match has; a match holds every record of a person up to
  // what a carrier takes of one person in one match (pp-specs PL017 C7, PL018; docs/FORMAT.md § Limits). An end move
  // is held whatever the log is, and judged where it is used.
  if (move.seat >= invitation_.players.size() || invitation_.players[move.seat] != from ||
      move.index >= limit::kMatchIndices) {
    return Receipt::Refused;
  }
  if (const auto bucket = moves_.find(move.index);
      (bucket == moves_.end() || !bucket->second.contains(moveHashOf(bytes))) &&
      recordsOf(move.seat) >= limit::kPerPerson) {
    return Receipt::Refused;
  }
  const Receipt r = add(from, Bytes(bytes.begin(), bytes.end()), std::move(move));
  resendLost();
  return r;
}

void Match::startIfReady() {
  // The inviter starts once every other seat has accepted, naming the acceptance with the lowest hash of each: any
  // device of the inviter's person, from the secret its seed derives (one whose seed no longer opens the start
  // commitment cannot start: Due::Stuck).
  if (self_ != invitation_.inviter || started() || moves_.contains(0))
    return;
  const Digest secret = ownStartSecret();
  if (startCommitment(secret) != invitation_.start)
    return;
  Bytes payload(secret.begin(), secret.end());
  for (Seat s = 0; s < invitation_.players.size(); ++s) {
    if (s == invitation_.inviter)
      continue;
    const auto it = acceptances_.find(s);
    if (it == acceptances_.end() || it->second.empty())
      return;
    const Digest& lowest = it->second.begin()->first;
    payload.insert(payload.end(), lowest.begin(), lowest.end());
  }
  (void)make(Action::Reveal, std::move(payload));
}

Roe<void> Match::make(Action action, Bytes payload) {
  if (auto ok = mayMake(); !ok)
    return ok.error();
  if (log_.size() >= limit::kMatchIndices)
    return Error("the match is at its longest");
  Move move;
  move.match = id_;
  move.index = log_.size();
  move.previous = previousAt(move.index);
  move.seat = self_;
  move.state = stateHash(move.index, position_);
  move.action = action;
  move.payload = std::move(payload);
  auto bytes = encode(move);
  if (!bytes) {
    return bytes.error();
  }
  const MoveHash hash = moveHashOf(*bytes);
  Held held{*bytes, move, {selfId_}};
  if (fits(held, move.index, position_) != Fit::Yes) {
    return Error("not allowed now");
  }
  if (move.index > 0 && ofTheTurn(action) && movedInOpenStep(self_)) {
    return Error("this seat has moved in this step");
  }
  if (action == Action::Reveal && position_.exchange) {
    const uint64_t begun = position_.exchange->begun;
    const RevealedOn here{begun, log_.at(begun - 1).hash, log_.at(begun).hash};
    if (std::none_of(revealedOn_.begin(), revealedOn_.end(),
                     [&](const RevealedOn& r) { return r.begun == here.begun && r.before == here.before; })) {
      std::erase_if(revealedOn_, [this](const RevealedOn& r) { return finished(r); });
      if (revealedOn_.size() >= limit::kKeptEntries)
        return Error("too many exchanges kept");
      revealedOn_.push_back(here);
    }
  }
  own_.insert(hash);
  place(hash, hold(hash, std::move(held)));
  settle();
  outbox_.push_back(std::move(*bytes));
  return {};
}

void Match::resendLost() {
  // An own move that lost its index to another made again at the next, if it still fits there (docs/KIT.md).
  if (log_.empty())
    return;
  const uint64_t last = log_.size() - 1;
  const auto bucket = moves_.find(last);
  if (bucket == moves_.end())
    return;
  // This device's moves at that index, the lower hash first: read off the smaller of the two sets.
  std::vector<MoveHash> mine;
  if (own_.size() < bucket->second.size()) {
    for (const MoveHash& h : own_)
      if (bucket->second.contains(h))
        mine.push_back(h);
  } else {
    for (const auto& [h, m] : bucket->second)
      if (own_.contains(h))
        mine.push_back(h);
  }
  for (const MoveHash& hash : mine) {
    const Held& m = bucket->second.at(hash);
    const auto& stood = log_[last].moves;
    if (std::find(stood.begin(), stood.end(), hash) != stood.end() || resent_.contains(hash))
      continue;
    resent_.insert(hash);
    if (m.move.action == Action::Commit) {
      // A commitment names the exchange: the index it began at and the move before it. A commit that lost the
      // exchange's first index to a move outside the exchange (a draw offer) finds it beginning later: commit again
      // to the same choice, with the secret for the exchange as the log has it now. The choice is kept, whether or
      // not the commit made again fits: it goes only when finished with.
      const Bytes* choice = nullptr;
      for (const Sealed& sc : sealed_) {
        if (sc.commits.contains(hash))
          choice = &sc.choice;
      }
      if (choice)
        (void)commitWith(*choice, hash);
      else if (turnAt(position_).kind == TurnKind::Chance)
        (void)commitWith({}, std::nullopt);
      return;
    }
    (void)make(m.move.action, m.move.payload);
    return;
  }
}

Roe<void> Match::accept() {
  if (self_ == invitation_.inviter)
    return Error("the inviter does not accept its own invitation");
  if (started())
    return Error("the match has started");
  Acceptance acc;
  acc.match = id_;
  acc.seat = self_;
  if (auto ok = mayMake(); !ok)
    return ok.error();
  // Every device of the person makes the same acceptance: one record.
  acc.secret = acceptanceSecret(seed_, id_, self_);
  auto bytes = encode(acc);
  if (!bytes)
    return bytes.error();
  const Digest hash = acceptanceHashOf(*bytes);
  if (acceptanceFor(self_, hash))
    return Error("accepted already");
  acceptances_[self_].emplace(hash, acc);
  outbox_.push_back(std::move(*bytes));
  rebuild(); // a start held already may name this acceptance (another device of the person made it)
  return {};
}

Roe<void> Match::play(std::span<const uint8_t> move) {
  return make(Action::Play, Bytes(move.begin(), move.end()));
}

Roe<void> Match::commit(std::span<const uint8_t> choice) {
  return commitWith(Bytes(choice.begin(), choice.end()), std::nullopt);
}

Roe<void> Match::commitWith(Bytes choice, std::optional<MoveHash> lost) {
  if (!started())
    return Error("the match has not started");
  const TurnKind kind = turnAt(position_).kind;
  if (kind == TurnKind::Chance && !choice.empty())
    return Error("a chance turn takes no choice");
  if (kind == TurnKind::Chance && !seedIsTheSeats())
    return Error("this device's seed is not the one its seat started with");
  // PL016: a device commits once for a step of commitments: a second, different one would be a double (its seat's
  // give-up). A commit kept at this index counts unless it is held after another step.
  if (kind == TurnKind::Sealed && !lost) {
    const uint64_t here = log_.size();
    for (const Sealed& sc : sealed_) {
      for (const auto& [hash, index] : sc.commits) {
        if (index != here)
          continue;
        const auto bucket = moves_.find(index);
        const bool elsewhere = bucket != moves_.end() && bucket->second.contains(hash) &&
                               bucket->second.at(hash).move.previous != previousAt(here);
        if (!elsewhere)
          return Error("this device has committed for this step");
      }
    }
  }
  // PL016: nor when its seat's commitment for this step is held from any device (one the person made elsewhere,
  // or this device's own given back after restoring older kept bytes): only devices that have not heard each other
  // can double.
  if (kind == TurnKind::Sealed && movedInOpenStep(self_))
    return Error("this seat has committed for this step");
  if (choice.size() > limit::kSealedBytes)
    return Error("a sealed choice over the format's limit");
  // A sealed choice is kept by this device until its exchange has ended; chance needs nothing kept. Choices this
  // device is done with go first, so the limit counts only those that may still be needed.
  const bool sealed = kind == TurnKind::Sealed;
  Sealed* again = nullptr;
  if (sealed) {
    std::erase_if(sealed_, [this](const Sealed& sc) { return finished(sc); });
    for (Sealed& sc : sealed_)
      if (lost && sc.commits.contains(*lost))
        again = &sc;
    if (lost && !again)
      return Error("the choice is finished with");
    if (again ? again->commits.size() >= limit::kCommitsPerChoice : sealed_.size() >= limit::kKeptEntries)
      return Error("too many sealed choices kept");
  }
  // The secret names the exchange where it is used: the index it began at and the move before it, so it differs across
  // a fork before the exchange: were the log replaced from one, the seat's secret revealed on the first branch is not
  // its secret on the second (pp-specs PL010). Across a fork inside the exchange it is the same secret.
  const uint64_t exchange = position_.exchange ? position_.exchange->begun : log_.size();
  const Digest secret = exchangeSecret(seed_, id_, exchange, log_.at(exchange - 1).hash, self_, choice);
  const Digest c = commitmentOf(id_, exchange, self_, secret, choice);
  const uint64_t index = log_.size(); // the commit move's own index, which finished() looks it up at
  if (auto r = make(Action::Commit, Bytes(c.begin(), c.end())); !r) {
    return r;
  }
  if (sealed) {
    const MoveHash made = moveHashOf(outbox_.back());
    if (again)
      again->commits.emplace(made, index);
    else
      sealed_.push_back(Sealed{std::move(choice), {{made, index}}});
  }
  return {};
}

std::optional<Bytes> Match::revealPayload() const {
  if (!position_.exchange)
    return std::nullopt;
  const Exchange& ex = *position_.exchange;
  const auto mine = ex.commitments.find(self_);
  if (mine == ex.commitments.end())
    return std::nullopt;
  // The choices this device could have committed to here: none for chance, else each sealed choice it keeps.
  const bool chance = turnAt(position_).kind == TurnKind::Chance;
  const Bytes none;
  std::vector<const Bytes*> choices;
  if (chance)
    choices.push_back(&none);
  for (const Sealed& sc : sealed_)
    if (!chance)
      choices.push_back(&sc.choice);
  for (const Bytes* choice : choices) {
    const Digest secret = exchangeSecret(seed_, id_, ex.begun, log_.at(ex.begun - 1).hash, self_, *choice);
    if (commitmentOf(id_, ex.begun, self_, secret, *choice) != mine->second)
      continue;
    Bytes payload(secret.begin(), secret.end());
    payload.insert(payload.end(), choice->begin(), choice->end());
    return payload;
  }
  return std::nullopt;
}

bool Match::seedIsTheSeats() const {
  // PL016: whether this device's seed is the one its seat started the match with: the inviter's start secret, or
  // the acceptance the start names for this seat. One derivation, so a device on another seed (the account's key
  // changed) does not commit for chance by itself beside one on the old seed.
  if (self_ == invitation_.inviter)
    return startCommitment(ownStartSecret()) == invitation_.start;
  if (log_.empty())
    return true;
  const Move& start = moves_.at(0).at(log_[0].moves.front()).move;
  size_t at32 = 32;
  for (Seat s = 0; s < invitation_.players.size(); ++s) {
    if (s == invitation_.inviter)
      continue;
    if (s == self_) {
      const Acceptance* acc = acceptanceFor(s, digestFrom(std::span(start.payload).subspan(at32, 32)));
      return acc && acc->secret == acceptanceSecret(seed_, id_, self_);
    }
    at32 += 32;
  }
  return false;
}

bool Match::madeTheCommitHere() const {
  if (!position_.exchange)
    return false;
  // This seat's commit in the exchange's step of commitments.
  const uint64_t begun = position_.exchange->begun;
  for (const MoveHash& h : log_.at(begun).moves) {
    if (moves_.at(begun).at(h).move.seat != self_)
      continue;
    return std::any_of(sealed_.begin(), sealed_.end(), [&](const Sealed& sc) { return sc.commits.contains(h); });
  }
  return false;
}

bool Match::revealedOnAnotherStep() const {
  if (!position_.exchange)
    return false;
  const uint64_t begun = position_.exchange->begun;
  const MoveHash& before = log_.at(begun - 1).hash;
  const MoveHash& step = log_.at(begun).hash;
  return std::any_of(revealedOn_.begin(), revealedOn_.end(),
                     [&](const RevealedOn& r) { return r.begun == begun && r.before == before && r.step != step; });
}

Roe<void> Match::reveal() {
  if (!position_.exchange)
    return Error("no exchange to reveal in");
  if (!position_.exchange->commitments.contains(self_))
    return Error("this seat has not committed in this exchange");
  if (revealedOnAnotherStep())
    return Error("this device revealed on another step of commitments in this exchange");
  auto payload = revealPayload();
  if (!payload)
    return Error("this device cannot open this seat's commitment");
  return make(Action::Reveal, std::move(*payload));
}

Roe<void> Match::giveUp() {
  return make(Action::GiveUp, {});
}
Roe<void> Match::end() {
  if (!started())
    return Error("the match has not started");
  if (invitation_.players.size() < 3)
    return Error("a match of two ends by giving up or a draw agreed");
  // Every device of the person makes the same end move here: one record.
  const uint64_t index = log_.size();
  if (const auto bucket = moves_.find(index); bucket != moves_.end()) {
    for (const auto& [hash, m] : bucket->second)
      if (m.move.seat == self_ && m.move.action == Action::End && m.move.previous == previousAt(index))
        return Error("this seat has ended here");
  }
  return make(Action::End, {});
}
Roe<void> Match::offerDraw() {
  if (started() && position_.asideOf(self_) + offerCost(invitation_.players.size()) > limit::kAsidePerSeat)
    return Error("this seat has made the most draw offers a match takes");
  return make(Action::OfferDraw, {});
}
Roe<void> Match::acceptDraw() {
  return make(Action::AcceptDraw, {});
}

size_t Match::recordsOf(Seat seat) const {
  size_t n = seat == invitation_.inviter ? 1 : 0;
  if (const auto it = acceptances_.find(seat); it != acceptances_.end())
    n += it->second.size();
  if (const auto it = movesOf_.find(seat); it != movesOf_.end())
    n += it->second;
  return n;
}

Roe<void> Match::mayMake() const {
  if (barred_)
    return Error("the carrier takes no more records of this person in this match");
  if (outbox_.size() >= limit::kKeptEntries)
    return Error("the outbox is full: hand it to the carrier first");
  // The records of this person the match holds: no more than a carrier takes of one person in one match (PL017 C7).
  if (recordsOf(self_) >= limit::kPerPerson)
    return Error("this person has made the most records a match takes");
  return {};
}

void Match::putBack(std::vector<Bytes> records) {
  records.insert(records.end(), std::make_move_iterator(outbox_.begin()), std::make_move_iterator(outbox_.end()));
  outbox_ = std::move(records);
}

void Match::bar() {
  // What the carrier never took never reached anyone: it leaves the match too, so this device holds what the others
  // can hold (PL017 C7).
  barred_ = true;
  bool removed = false;
  for (const Bytes& bytes : outbox_) {
    const auto record = decode(bytes);
    if (!record)
      continue;
    if (const auto* move = std::get_if<Move>(&*record)) {
      const MoveHash hash = moveHashOf(bytes);
      if (const auto it = moves_.find(move->index); it != moves_.end() && it->second.erase(hash) > 0) {
        if (it->second.empty())
          moves_.erase(it);
        own_.erase(hash);
        removed = true;
      }
    } else if (const auto* acc = std::get_if<Acceptance>(&*record)) {
      if (const auto it = acceptances_.find(acc->seat); it != acceptances_.end()) {
        it->second.erase(acceptanceHashOf(bytes));
        if (it->second.empty())
          acceptances_.erase(it);
        removed = true;
      }
    }
  }
  outbox_.clear();
  // The tree again from what is held: a move taken away can change any pick below it.
  if (!removed)
    return;
  naming_.clear();
  commitmentsAt_.clear();
  turnNaming_.clear();
  namedByReveal_.clear();
  revealsOpening_.clear();
  revealStates_.clear();
  startsNaming_.clear();
  movesOf_.clear();
  auto held = std::exchange(moves_, {});
  for (auto& [index, bucket] : held)
    for (auto& [hash, m] : bucket)
      hold(hash, std::move(m));
  rebuild();
}

std::vector<Bytes> Match::takeOutbox() {
  return std::exchange(outbox_, {});
}

} // namespace pp::play
