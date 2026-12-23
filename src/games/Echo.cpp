#include "play/games/Echo.h"

#include "play/Record.h"

#include <algorithm>
#include <array>

namespace pp::play::games {
namespace {

constexpr size_t kSeats = Echo::kMaxPlayers;
constexpr size_t kMaxTopics = 3;
constexpr size_t kMinOptions = 3;
constexpr size_t kMaxOptions = 7;
constexpr size_t kMaxRounds = 64;
constexpr uint8_t kOwn = 3; // the state's topic when the picker wrote their own

enum Phase : uint8_t { kTopics = 0, kOptions = 1, kSealed = 2, kOver = 3 };

struct State {
  uint8_t players = 0;
  uint8_t rounds = 0;
  uint8_t round = 0;
  uint8_t setter = 0;
  uint8_t phase = kTopics;
  uint8_t topic = 0;
  uint8_t played = 0; // bits: the seats whose choice is played this round
  std::array<uint8_t, kSeats> choices{};
  std::array<uint8_t, kSeats> points{};
  std::vector<Bytes> topics;
  Bytes own;
  std::vector<Bytes> options;

  Seat picker() const { return static_cast<Seat>((setter + 1) % players); }
  uint8_t all() const { return static_cast<uint8_t>((1u << players) - 1); }
};

// Reads texts: a u8 length (1 to kTextBytes) and the bytes, `count` times, all different.
bool readTexts(std::span<const uint8_t> b, size_t& at, size_t count, std::vector<Bytes>& out) {
  for (size_t i = 0; i < count; ++i) {
    if (at >= b.size())
      return false;
    const size_t n = b[at++];
    if (n == 0 || n > Echo::kTextBytes || b.size() - at < n)
      return false;
    Bytes text(b.begin() + static_cast<std::ptrdiff_t>(at), b.begin() + static_cast<std::ptrdiff_t>(at + n));
    if (std::find(out.begin(), out.end(), text) != out.end())
      return false;
    out.push_back(std::move(text));
    at += n;
  }
  return true;
}

void writeText(Bytes& out, const Bytes& text) {
  out.push_back(static_cast<uint8_t>(text.size()));
  out.insert(out.end(), text.begin(), text.end());
}

// The state's bytes, or nothing when they are not a state of this game: every field in range, and empty what the
// phase has not reached.
std::optional<State> parse(std::span<const uint8_t> b) {
  constexpr size_t kFixed = 7 + 2 * kSeats;
  if (b.size() < kFixed + 2)
    return std::nullopt;
  State s;
  s.players = b[0];
  s.rounds = b[1];
  s.round = b[2];
  s.setter = b[3];
  s.phase = b[4];
  s.topic = b[5];
  const uint8_t options = b[6];
  s.played = b[7];
  if (s.players < Echo::kMinPlayers || s.players > Echo::kMaxPlayers || s.rounds == 0 || s.rounds > kMaxRounds ||
      s.round > s.rounds || s.setter >= s.players || s.phase > kOver || (s.phase == kOver) != (s.round == s.rounds))
    return std::nullopt;
  if ((s.played & ~s.all()) != 0 || (s.phase != kSealed && s.played != 0))
    return std::nullopt;
  size_t at = 8;
  for (size_t k = 0; k < kSeats; ++k, ++at) {
    s.choices[k] = b[at];
    const bool played = k < s.players && (s.played >> k) & 1;
    if (played ? s.choices[k] >= options : s.choices[k] != 0)
      return std::nullopt;
  }
  for (size_t k = 0; k < kSeats; ++k, ++at) {
    s.points[k] = b[at];
    if (k >= s.players ? s.points[k] != 0 : s.points[k] > 2 * kMaxRounds)
      return std::nullopt;
  }
  const size_t topics = b[at++];
  if (!readTexts(b, at, topics, s.topics) || at >= b.size())
    return std::nullopt;
  const size_t own = b[at++];
  if (own > Echo::kTextBytes || b.size() - at < own)
    return std::nullopt;
  s.own.assign(b.begin() + static_cast<std::ptrdiff_t>(at), b.begin() + static_cast<std::ptrdiff_t>(at + own));
  at += own;
  if (!readTexts(b, at, options, s.options) || at != b.size())
    return std::nullopt;
  const bool hasTopics = s.phase == kOptions || s.phase == kSealed;
  const bool hasOptions = s.phase == kSealed;
  if (hasTopics ? topics < 1 || topics > kMaxTopics : topics != 0)
    return std::nullopt;
  if (hasOptions ? options < kMinOptions || options > kMaxOptions : options != 0)
    return std::nullopt;
  if (hasOptions ? (s.topic == kOwn ? own == 0 : s.topic >= topics || own != 0) : s.topic != 0 || own != 0)
    return std::nullopt;
  return s;
}

Bytes encode(const State& s) {
  Bytes b{s.players, s.rounds, s.round, s.setter, s.phase, s.topic, static_cast<uint8_t>(s.options.size()), s.played};
  b.insert(b.end(), s.choices.begin(), s.choices.end());
  b.insert(b.end(), s.points.begin(), s.points.end());
  b.push_back(static_cast<uint8_t>(s.topics.size()));
  for (const Bytes& t : s.topics)
    writeText(b, t);
  writeText(b, s.own);
  for (const Bytes& o : s.options)
    writeText(b, o);
  return b;
}

// The round scored and the next begun, or the match over after the last.
void nextRound(State& s, std::optional<uint8_t> truth, const std::array<std::optional<uint8_t>, kSeats>& guesses) {
  if (truth) {
    const Seat picker = s.picker();
    size_t right = 0;
    for (Seat k = 0; k < s.players; ++k)
      right += k != picker && guesses[k] == truth;
    const bool pickerScores = right > 0 && right < s.players - 1u;
    if (pickerScores) {
      ++s.points[picker];
      if (s.topic != kOwn)
        ++s.points[s.setter];
    }
  }
  s.setter = s.picker();
  ++s.round;
  s.phase = s.round == s.rounds ? kOver : kTopics;
  s.topic = 0;
  s.played = 0;
  s.choices.fill(0);
  s.topics.clear();
  s.own.clear();
  s.options.clear();
}

// The match over on the points: the most win, all level is a draw. With `without` (a seat that gave up): of the other
// seats, those with the most points win, and it is never a draw.
Outcome onPoints(const State& s, std::optional<Seat> without = std::nullopt) {
  uint8_t best = 0;
  for (Seat k = 0; k < s.players; ++k)
    if (k != without)
      best = std::max(best, s.points[k]);
  Outcome o{Outcome::Kind::Won, {}};
  for (Seat k = 0; k < s.players; ++k)
    if (k != without && s.points[k] == best)
      o.seats.push_back(k);
  if (!without && o.seats.size() == s.players)
    return Outcome{Outcome::Kind::Drawn, {}};
  return o;
}

// The open round scored from the reveals held for it (pp-specs PL015): a guesser with no reveal counts as wrong;
// with no reveal of the picker every revealed guess counts as right, so the picker scores nothing.
void scoreOpenRound(State& s, std::span<const HeldMove> open) {
  if (s.phase != kSealed)
    return;
  std::array<std::optional<uint8_t>, kSeats> guesses{};
  for (Seat k = 0; k < s.players; ++k)
    if ((s.played >> k) & 1)
      guesses[k] = s.choices[k];
  for (const HeldMove& h : open) {
    // A reveal's payload is its secret (32 bytes) and the choice.
    if (h.action == Action::Reveal && h.seat < s.players && h.payload.size() == limit::kSecretBytes + 1 &&
        h.payload[limit::kSecretBytes] < s.options.size() && !guesses[h.seat])
      guesses[h.seat] = h.payload[limit::kSecretBytes];
  }
  nextRound(s, guesses[s.picker()], guesses);
}

} // namespace

std::optional<Echo::View> Echo::view(std::span<const uint8_t> state) {
  const auto s = parse(state);
  if (!s)
    return std::nullopt;
  View v;
  v.players = s->players;
  v.rounds = s->rounds;
  v.round = s->round;
  v.setter = s->setter;
  v.picker = s->picker();
  v.phase = s->phase;
  v.topics = s->topics;
  if (s->phase == kSealed && s->topic != kOwn)
    v.topic = s->topic;
  v.ownTopic = s->own;
  v.options = s->options;
  v.points.assign(s->points.begin(), s->points.begin() + s->players);
  return v;
}

size_t Echo::maxStateBytes() const {
  return 8 + 2 * kSeats + 1 + kMaxTopics * (1 + kTextBytes) + 1 + kTextBytes + kMaxOptions * (1 + kTextBytes);
}

Roe<Bytes> Echo::start(size_t players, std::span<const uint8_t> options, const Digest& chance) const {
  if (players < kMinPlayers || players > kMaxPlayers)
    return Error("echo is for three to eight players");
  if (options.size() > 1 || (options.size() == 1 && (options[0] == 0 || options[0] > kMaxRounds)))
    return Error("echo's options: none, or the number of rounds (1 to 64)");
  State s;
  s.players = static_cast<uint8_t>(players);
  s.rounds = options.empty() ? s.players : options[0];
  s.setter = static_cast<uint8_t>(chance[0] % players);
  return encode(s);
}

Turn Echo::turn(std::span<const uint8_t> state) const {
  const auto s = parse(state);
  if (!s || s->phase == kOver)
    return {};
  if (s->phase == kTopics)
    return Turn{TurnKind::Open, {s->setter}};
  if (s->phase == kOptions)
    return Turn{TurnKind::Open, {s->picker()}};
  Turn t{TurnKind::Sealed, {}};
  for (Seat k = 0; k < s->players; ++k)
    t.seats.push_back(k);
  return t;
}

Roe<Bytes> Echo::play(std::span<const uint8_t> state, Seat seat, std::span<const uint8_t> move) const {
  auto s = parse(state);
  if (!s || s->phase == kOver || seat >= s->players)
    return Error("not a move here");
  size_t at = 0;
  switch (s->phase) {
    case kTopics: {
      if (seat != s->setter || move.empty() || move[0] < 1 || move[0] > kMaxTopics)
        return Error("the setter writes one to three topics");
      at = 1;
      if (!readTexts(move, at, move[0], s->topics) || at != move.size())
        return Error("topics: 1 to 80 bytes each, all different");
      s->phase = kOptions;
      return encode(*s);
    }
    case kOptions: {
      if (seat != s->picker() || move.empty())
        return Error("the picker puts up the options");
      const uint8_t topic = move[at++];
      if (topic == kOwnTopic) {
        std::vector<Bytes> own;
        if (!readTexts(move, at, 1, own))
          return Error("the picker's own topic: 1 to 80 bytes");
        s->own = std::move(own.front());
        s->topic = kOwn;
      } else if (topic < s->topics.size()) {
        s->topic = topic;
      } else {
        return Error("no such topic");
      }
      if (at >= move.size() || move[at] < kMinOptions || move[at] > kMaxOptions)
        return Error("three to seven options");
      const uint8_t count = move[at++];
      if (!readTexts(move, at, count, s->options) || at != move.size())
        return Error("options: 1 to 80 bytes each, all different");
      s->phase = kSealed;
      return encode(*s);
    }
    case kSealed: {
      if ((s->played >> seat) & 1 || move.size() != 1 || move[0] >= s->options.size())
        return Error("a choice among the options");
      s->choices[seat] = move[0];
      s->played = static_cast<uint8_t>(s->played | (1u << seat));
      if (s->played != s->all())
        return encode(*s);
      std::array<std::optional<uint8_t>, kSeats> guesses{};
      for (Seat k = 0; k < s->players; ++k)
        guesses[k] = s->choices[k];
      nextRound(*s, s->choices[s->picker()], guesses);
      return encode(*s);
    }
    default:
      return Error("not a move here");
  }
}

std::optional<Outcome> Echo::outcome(std::span<const uint8_t> state) const {
  const auto s = parse(state);
  if (!s || s->phase != kOver)
    return std::nullopt;
  return onPoints(*s);
}

std::optional<Outcome> Echo::ending(std::span<const uint8_t> state, std::span<const HeldMove> open) const {
  // The open round scored from the moves held, then the match ends on the points.
  auto s = parse(state);
  if (!s)
    return std::nullopt;
  scoreOpenRound(*s, open);
  return onPoints(*s);
}

std::optional<Outcome> Echo::gaveUp(std::span<const uint8_t> state, Seat seat, std::span<const HeldMove> open) const {
  // Scored as an ending, and the seat that gave up is not among the winners (pp-specs PL015): of the other seats,
  // those with the most points win, never a draw.
  auto s = parse(state);
  if (!s || seat >= s->players)
    return std::nullopt;
  scoreOpenRound(*s, open);
  return onPoints(*s, seat);
}

std::vector<Bytes> Echo::moves(std::span<const uint8_t> state, Seat seat) const {
  // Only a choice can be listed; texts are a person's.
  const auto s = parse(state);
  if (!s || s->phase != kSealed || seat >= s->players || (s->played >> seat) & 1)
    return {};
  std::vector<Bytes> out;
  for (uint8_t i = 0; i < s->options.size(); ++i)
    out.push_back(Bytes{i});
  return out;
}

} // namespace pp::play::games
