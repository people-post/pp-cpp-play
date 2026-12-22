#include "play/Match.h"

#include <algorithm>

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

bool contains(const std::vector<Seat>& seats, Seat seat) {
  return std::find(seats.begin(), seats.end(), seat) != seats.end();
}

} // namespace

Roe<Bytes> Rules::chance(std::span<const uint8_t>, const Digest&) const {
  return Error("the game has no chance turns");
}

std::vector<Bytes> Rules::moves(std::span<const uint8_t>, Seat) const {
  return {};
}

Match::Match(std::shared_ptr<const Rules> rules, Invitation invitation, MatchId id, PlayerId self)
    : rules_(std::move(rules)), invitation_(std::move(invitation)), id_(id), selfId_(std::move(self)), positions_(1) {
  for (size_t i = 0; i < invitation_.players.size(); ++i) {
    if (invitation_.players[i] == selfId_) {
      self_ = static_cast<Seat>(i);
    }
  }
}

Roe<Match> Match::invite(std::shared_ptr<const Rules> rules, std::vector<PlayerId> players, PlayerId self,
                         Bytes options, RandomSource& random) {
  const auto at = std::find(players.begin(), players.end(), self);
  if (!rules || at == players.end()) {
    return Error("the inviter must be one of the players");
  }
  if (auto first = rules->start(players.size(), options, Digest{}); !first) {
    return first.error();
  }
  Digest secret{};
  random.fill(secret);
  Invitation inv;
  inv.game = std::string(rules->game());
  inv.rules = rules->version();
  inv.options = std::move(options);
  inv.players = std::move(players);
  inv.inviter = static_cast<Seat>(at - inv.players.begin());
  inv.start = startCommitment(secret);
  auto bytes = encode(inv);
  if (!bytes) {
    return bytes.error();
  }
  Match m(std::move(rules), inv, matchIdOf(*bytes), std::move(self));
  m.startSecret_ = secret;
  m.outbox_.push_back(std::move(*bytes));
  return m;
}

Roe<Match> Match::open(std::span<const uint8_t> invitation, const PlayerId& from, std::shared_ptr<const Rules> rules,
                       PlayerId self) {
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
  return Match(std::move(rules), *inv, matchIdOf(invitation), std::move(self));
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
  if (!started()) {
    return self_ != invitation_.inviter && !acceptances_.contains(self_) ? Due::Accept : Due::Nothing;
  }
  const Turn t = turn();
  if (position_.outcome || std::find(t.seats.begin(), t.seats.end(), self_) == t.seats.end())
    return Due::Nothing;
  if (t.kind == TurnKind::Open)
    return Due::Play;
  const Exchange* ex = position_.exchange ? &*position_.exchange : nullptr;
  if (!ex || !ex->commitments.contains(self_))
    return Due::Commit;
  if (ex->commitments.size() == t.seats.size() && !ex->revealed.contains(self_))
    return Due::Reveal;
  return Due::Nothing;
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
      case Action::OfferDraw:
        allowed = !at.drawOffer;
        break;
      case Action::AcceptDraw:
        allowed = at.drawOffer && *at.drawOffer != mv.seat && !at.drawAccepted.contains(mv.seat);
        break;
      case Action::Play:
        allowed = turn.kind == TurnKind::Open && contains(turn.seats, mv.seat) &&
                  static_cast<bool>(rules_->play(at.state, mv.seat, mv.payload));
        break;
      case Action::Commit:
        allowed = turn.kind != TurnKind::Open && contains(turn.seats, mv.seat) &&
                  (!at.exchange || !at.exchange->commitments.contains(mv.seat));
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

Match::Position Match::apply(const Held& m, const Position& at) const {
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
      case Action::OfferDraw:
        next.drawOffer = mv.seat;
        next.drawAccepted.clear();
        return next;
      case Action::AcceptDraw:
        next.drawAccepted.insert(mv.seat);
        if (next.drawAccepted.size() + 1 == invitation_.players.size()) {
          next.outcome = Outcome{Outcome::Kind::Drawn, {}};
        }
        return next;
      case Action::Play:
        next.state = *rules_->play(at.state, mv.seat, mv.payload);
        break;
      case Action::Commit:
        if (!next.exchange) {
          next.exchange = Exchange{mv.index, {}, {}};
        }
        next.exchange->commitments[mv.seat] = digestFrom(mv.payload);
        break;
      case Action::Reveal: {
        next.exchange->revealed[mv.seat] = {digestFrom(mv.payload), Bytes(mv.payload.begin() + 32, mv.payload.end())};
        const Turn turn = turnAt(at);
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
  if (!next.outcome && !next.state.empty()) {
    next.outcome = rules_->outcome(next.state);
  }
  return next;
}

void Match::settleFrom(uint64_t from) {
  // What stands before `from` does not change: the moves there, what they build on, and the positions are the same.
  from = std::min<uint64_t>(from, log_.size());
  log_.resize(from);
  if (positions_.empty())
    positions_.emplace_back();
  positions_.resize(from + 1);
  if (outOfStep_ && outOfStepIndex_ >= from)
    outOfStep_.reset();
  Position at = positions_[from];
  for (uint64_t index = from;; ++index) {
    const auto bucket = moves_.find(index);
    if (at.outcome || bucket == moves_.end()) {
      break;
    }
    const MoveHash previous = log_.empty() ? MoveHash{id_.bytes} : log_.back();
    // The moves that fit here; of them, those a fitting move of another seat at the next index builds on.
    std::vector<const Held*> fitting;
    for (const auto& [hash, m] : bucket->second) {
      if (m.move.previous != previous)
        continue;
      const Fit f = fits(m, index, at);
      if (f == Fit::Yes) {
        fitting.push_back(&m);
      } else if (f == Fit::OutOfStep && !outOfStep_) {
        outOfStep_ = hash;
        outOfStepIndex_ = index;
      }
    }
    if (fitting.empty()) {
      break;
    }
    std::vector<const Held*> builtOn;
    const auto nextBucket = moves_.find(index + 1);
    for (const Held* m : fitting) {
      if (nextBucket == moves_.end())
        break;
      const MoveHash h = moveHashOf(m->bytes);
      const Position after = apply(*m, at);
      for (const auto& [nh, n] : nextBucket->second) {
        if (n.move.previous == h && n.move.seat != m->move.seat && fits(n, index + 1, after) == Fit::Yes) {
          builtOn.push_back(m);
          break;
        }
      }
    }
    const auto& among = builtOn.empty() ? fitting : builtOn;
    const Held* pick = *std::min_element(among.begin(), among.end(), [](const Held* a, const Held* b) {
      return moveHashOf(a->bytes) < moveHashOf(b->bytes);
    });
    at = apply(*pick, at);
    log_.push_back(moveHashOf(pick->bytes));
    positions_.push_back(at);
  }
  position_ = std::move(at);
}

Receipt Match::add(const PlayerId& from, Bytes bytes, Move move) {
  const MoveHash hash = moveHashOf(bytes);
  const uint64_t arrived = move.index;
  auto& bucket = moves_[move.index];
  if (const auto it = bucket.find(hash); it != bucket.end()) {
    const bool known = it->second.senders.contains(from);
    it->second.senders.insert(from);
    if (known) {
      return Receipt::Duplicate;
    }
  } else {
    bucket.emplace(hash, Held{std::move(bytes), std::move(move), {from}});
  }
  settleAround(arrived);
  if (std::find(log_.begin(), log_.end(), hash) != log_.end()) {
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
  if (firstMove || (index > 0 && index <= log_.size() && log_[index - 1] == m.move.previous)) {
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
    if (i - 1 < log_.size() && log_[i - 1] == previous)
      return Receipt::Kept;
    const auto prev = moves_.find(i - 1);
    if (prev == moves_.end() || !prev->second.contains(previous))
      return Receipt::Held;
    previous = prev->second.at(previous).move.previous;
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
    if (const auto held = acceptances_.find(acc->seat);
        held != acceptances_.end() && held->second.size() >= limit::kHeldPerSeat) {
      return Receipt::Refused;
    }
    // After the start, only the acceptances index 0 names count: another is refused (docs/FORMAT.md).
    if (started())
      return Receipt::Refused;
    acceptances_[acc->seat].emplace(hash, *acc);
    startIfReady();
    settleFrom(0);
    return Receipt::Taken;
  }
  if (std::holds_alternative<Invitation>(*record)) {
    return matchIdOf(bytes) == id_ ? Receipt::Duplicate : Receipt::OtherMatch;
  }
  auto& move = std::get<Move>(*record);
  if (move.match != id_)
    return Receipt::OtherMatch;
  // Only the seat's own person moves for it, and what a match holds off its log is bounded (docs/FORMAT.md § Limits).
  if (move.seat >= invitation_.players.size() || invitation_.players[move.seat] != from ||
      move.index > log_.size() + limit::kAheadOfLog) {
    return Receipt::Refused;
  }
  if (const auto bucket = moves_.find(move.index); bucket != moves_.end()) {
    const MoveHash hash = moveHashOf(bytes);
    const auto ofSeat = std::count_if(bucket->second.begin(), bucket->second.end(),
                                      [&](const auto& held) { return held.second.move.seat == move.seat; });
    if (!bucket->second.contains(hash) && static_cast<size_t>(ofSeat) >= limit::kHeldPerSeat)
      return Receipt::Refused;
  }
  const Receipt r = add(from, Bytes(bytes.begin(), bytes.end()), std::move(move));
  resendLost();
  return r;
}

void Match::startIfReady() {
  // The inviter starts once every other seat has accepted, naming the acceptance with the lowest hash of each.
  if (self_ != invitation_.inviter || !startSecret_ || started() || moves_.contains(0))
    return;
  Bytes payload(startSecret_->begin(), startSecret_->end());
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
  if (outbox_.size() >= limit::kKeptEntries) {
    return Error("the outbox is full: hand it to the carrier first");
  }
  Move move;
  move.match = id_;
  move.index = log_.size();
  move.previous = log_.empty() ? MoveHash{id_.bytes} : log_.back();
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
  own_.insert(hash);
  moves_[move.index].emplace(hash, std::move(held));
  settleAround(move.index);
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
  for (const auto& [hash, m] : bucket->second) {
    if (!own_.contains(hash) || hash == log_[last] || resent_.contains(hash))
      continue;
    resent_.insert(hash);
    if (m.move.action == Action::Commit) {
      // A commitment names the index its exchange began at. A commit that lost the exchange's first index to a move
      // outside the exchange (a draw offer) finds it beginning later: commit again to the same secret and choice
      // against the exchange as the log has it now.
      // The secret is kept, whether or not the commit made again fits: it goes only when used or unusable.
      for (size_t i = 0; i < secrets_.size(); ++i) {
        if (secrets_[i].commits.contains(hash)) {
          (void)commitWith(secrets_[i].secret, secrets_[i].choice, i);
          return;
        }
      }
      return;
    }
    (void)make(m.move.action, m.move.payload);
    return;
  }
}

Roe<void> Match::accept(RandomSource& random) {
  if (self_ == invitation_.inviter)
    return Error("the inviter does not accept its own invitation");
  if (started())
    return Error("the match has started");
  Acceptance acc;
  acc.match = id_;
  acc.seat = self_;
  if (outbox_.size() >= limit::kKeptEntries)
    return Error("the outbox is full: hand it to the carrier first");
  random.fill(acc.secret);
  auto bytes = encode(acc);
  if (!bytes)
    return bytes.error();
  acceptances_[self_].emplace(acceptanceHashOf(*bytes), acc);
  outbox_.push_back(std::move(*bytes));
  return {};
}

Roe<void> Match::play(std::span<const uint8_t> move) {
  return make(Action::Play, Bytes(move.begin(), move.end()));
}

Roe<void> Match::commit(std::span<const uint8_t> choice, RandomSource& random) {
  Digest secret{};
  random.fill(secret);
  return commitWith(secret, Bytes(choice.begin(), choice.end()), std::nullopt);
}

Roe<void> Match::commitWith(const Digest& secret, Bytes choice, std::optional<size_t> again) {
  // Secrets this device is done with go first, so the limit counts only those that may still be needed.
  const bool remaking = again.has_value();
  std::erase_if(secrets_, [this](const Secret& s) { return finished(s); });
  again.reset();
  for (size_t i = 0; remaking && i < secrets_.size(); ++i)
    if (secrets_[i].secret == secret && secrets_[i].choice == choice)
      again = i;
  if (remaking && !again)
    return Error("the secret is finished with");
  if (again) // a commit that can no longer be on the log need not be kept
    std::erase_if(secrets_[*again].commits, [this](const MoveHash& h) { return deadCommit(h); });
  if (again ? secrets_[*again].commits.size() >= limit::kCommitsPerSecret : secrets_.size() >= limit::kKeptEntries)
    return Error("too many commitments kept");
  const uint64_t exchange = position_.exchange ? position_.exchange->begun : log_.size();
  const Digest c = commitmentOf(id_, exchange, self_, secret, choice);
  if (auto r = make(Action::Commit, Bytes(c.begin(), c.end())); !r) {
    return r;
  }
  const MoveHash made = moveHashOf(outbox_.back());
  if (again) {
    secrets_[*again].commits.insert(made);
  } else {
    secrets_.push_back(Secret{secret, std::move(choice), {made}});
  }
  return {};
}

Roe<void> Match::reveal() {
  if (!position_.exchange)
    return Error("no exchange to reveal in");
  const auto mine = position_.exchange->commitments.find(self_);
  if (mine == position_.exchange->commitments.end())
    return Error("this seat has not committed in this exchange");
  // The secret whose commitment, for this exchange, is the one on the log.
  for (const Secret& s : secrets_) {
    if (commitmentOf(id_, position_.exchange->begun, self_, s.secret, s.choice) != mine->second)
      continue;
    Bytes payload(s.secret.begin(), s.secret.end());
    payload.insert(payload.end(), s.choice.begin(), s.choice.end());
    return make(Action::Reveal, std::move(payload));
  }
  return Error("this device holds no secret for this seat's commitment");
}

Roe<void> Match::giveUp() {
  return make(Action::GiveUp, {});
}
Roe<void> Match::offerDraw() {
  return make(Action::OfferDraw, {});
}
Roe<void> Match::acceptDraw() {
  return make(Action::AcceptDraw, {});
}

std::vector<Bytes> Match::takeOutbox() {
  return std::exchange(outbox_, {});
}

} // namespace pp::play
