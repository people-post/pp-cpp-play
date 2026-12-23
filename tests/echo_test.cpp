// Echo's rules (pp-specs programs/play PL015 as amended): the round, its scoring, an ending's and a give-up's scoring,
// the moves refused; then rounds played through the kit by three devices.

#include "play/Match.h"
#include "play/Record.h"
#include "play/games/Echo.h"
#include "people.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <initializer_list>
#include <memory>
#include <string_view>
#include <vector>

namespace pp::play {
namespace {

using games::Echo;
using testing::Counting;
using testing::kAlice;
using testing::kBob;
using testing::seedOf;

const PlayerId kCarol{"carol"};

Digest setterIs(Seat seat) {
  Digest d{};
  d[0] = seat;
  return d;
}

void addText(Bytes& out, std::string_view text) {
  out.push_back(static_cast<uint8_t>(text.size()));
  out.insert(out.end(), text.begin(), text.end());
}

Bytes topicsMove(std::initializer_list<std::string_view> topics) {
  Bytes m{static_cast<uint8_t>(topics.size())};
  for (std::string_view t : topics)
    addText(m, t);
  return m;
}

// `topic` is the setter's topic taken, or Echo::kOwnTopic with the picker's own in `own`.
Bytes optionsMove(uint8_t topic, std::initializer_list<std::string_view> options, std::string_view own = {}) {
  Bytes m{topic};
  if (topic == Echo::kOwnTopic)
    addText(m, own);
  m.push_back(static_cast<uint8_t>(options.size()));
  for (std::string_view o : options)
    addText(m, o);
  return m;
}

const Bytes kTopics = topicsMove({"a place you would go back to", "a smell from childhood"});
const Bytes kOptions = optionsMove(0, {"the sea", "a market", "a mountain hut"});

// A state at the sealed step of the first round: `players` seats, seat 0 sets, seat 1 picks.
Bytes sealedRound(size_t players, const Bytes& options = kOptions, uint8_t rounds = 2) {
  const Echo echo;
  const uint8_t r = rounds;
  auto s = echo.start(players, std::span(&r, 1), setterIs(0));
  EXPECT_TRUE(s);
  s = echo.play(*s, 0, kTopics);
  EXPECT_TRUE(s) << s.error().message;
  s = echo.play(*s, 1, options);
  EXPECT_TRUE(s) << s.error().message;
  return *s;
}

// Every seat's choice played in seat order; the state after.
Bytes chosen(const Bytes& state, const std::vector<uint8_t>& choices) {
  const Echo echo;
  Bytes s = state;
  for (Seat k = 0; k < choices.size(); ++k) {
    auto next = echo.play(s, k, std::span(&choices[k], 1));
    EXPECT_TRUE(next) << next.error().message;
    s = *next;
  }
  return s;
}

std::vector<uint8_t> pointsOf(const Bytes& state) {
  return Echo::view(state).value().points;
}

HeldMove revealOf(Seat seat, uint8_t choice) {
  Bytes payload(limit::kSecretBytes, 0x5a);
  payload.push_back(choice);
  return HeldMove{seat, Action::Reveal, payload};
}

TEST(Echo, StartsWithThreeToEightSeatsAndOneRoundPerSeatUnlessTheOptionsSay) {
  const Echo echo;
  EXPECT_FALSE(echo.start(2, {}, setterIs(0)));
  EXPECT_FALSE(echo.start(9, {}, setterIs(0)));
  for (const Bytes& bad : {Bytes{0}, Bytes{65}, Bytes{2, 2}})
    EXPECT_FALSE(echo.start(3, bad, setterIs(0)));
  const auto three = echo.start(3, {}, setterIs(4));
  ASSERT_TRUE(three);
  const auto v = Echo::view(*three).value();
  EXPECT_EQ(v.players, 3u);
  EXPECT_EQ(v.rounds, 3u);
  EXPECT_EQ(v.setter, 1u) << "from the start's chance";
  EXPECT_EQ(v.picker, 2u);
  const uint8_t five = 5;
  EXPECT_EQ(Echo::view(*echo.start(8, std::span(&five, 1), setterIs(0))).value().rounds, 5u);
  EXPECT_LE(three->size(), echo.maxStateBytes());
}

TEST(Echo, ARoundIsTheSettersTopicsThenThePickersOptionsThenEverySeatSealed) {
  const Echo echo;
  auto s = echo.start(4, {}, setterIs(3));
  ASSERT_TRUE(s);
  EXPECT_EQ(echo.turn(*s), (Turn{TurnKind::Open, {3}}));
  EXPECT_FALSE(echo.play(*s, 0, kTopics)) << "only the setter";
  s = echo.play(*s, 3, kTopics);
  ASSERT_TRUE(s);
  EXPECT_EQ(echo.turn(*s), (Turn{TurnKind::Open, {0}})) << "the next seat picks";
  EXPECT_FALSE(echo.play(*s, 3, kOptions)) << "only the picker";
  s = echo.play(*s, 0, kOptions);
  ASSERT_TRUE(s);
  EXPECT_EQ(echo.turn(*s), (Turn{TurnKind::Sealed, {0, 1, 2, 3}}));
  const auto v = Echo::view(*s).value();
  EXPECT_EQ(v.topics.size(), 2u);
  EXPECT_EQ(v.topic, std::optional<size_t>(0));
  EXPECT_EQ(v.options.size(), 3u);
  EXPECT_EQ(echo.moves(*s, 2), (std::vector<Bytes>{{0}, {1}, {2}}));
  s = chosen(*s, {1, 1, 0, 2});
  const auto after = Echo::view(*s).value();
  EXPECT_EQ(after.round, 1u);
  EXPECT_EQ(after.setter, 0u) << "the picker sets the next round";
  EXPECT_EQ(after.phase, 0u);
  EXPECT_TRUE(after.topics.empty());
  EXPECT_TRUE(after.options.empty());
}

TEST(Echo, ThePickerScoresWhenSomeButNotAllGuessRightAndTheSetterWithThem) {
  // Seat 0 sets, seat 1 picks; the picker's choice is the true option.
  struct Case {
    size_t players;
    std::vector<uint8_t> choices;
    std::vector<uint8_t> points;
  };
  const std::vector<Case> cases = {
      {3, {2, 2, 0}, {1, 1, 0}},       // one of two right
      {3, {2, 2, 2}, {0, 0, 0}},       // all right
      {3, {0, 2, 1}, {0, 0, 0}},       // none right
      {4, {2, 2, 2, 1}, {1, 1, 0, 0}}, // two of three right
      {4, {0, 2, 1, 1}, {0, 0, 0, 0}}, // none right
  };
  for (const Case& c : cases)
    EXPECT_EQ(pointsOf(chosen(sealedRound(c.players), c.choices)), c.points) << c.players;
  // The picker's own topic: the setter scores nothing.
  const Bytes own = optionsMove(Echo::kOwnTopic, {"x", "y", "z"}, "my own");
  EXPECT_EQ(Echo::view(sealedRound(3, own)).value().ownTopic, (Bytes{'m', 'y', ' ', 'o', 'w', 'n'}));
  EXPECT_EQ(Echo::view(sealedRound(3, own)).value().topic, std::nullopt);
  EXPECT_EQ(pointsOf(chosen(sealedRound(3, own), {2, 2, 0})), (std::vector<uint8_t>{0, 1, 0}));
}

TEST(Echo, AfterTheLastRoundTheMostPointsWinAndAllLevelIsADraw) {
  const Echo echo;
  // One round: the picker and the setter score, so both win; nobody scores, so a draw.
  const Bytes one = sealedRound(3, kOptions, 1);
  const Bytes scored = chosen(one, {2, 2, 0});
  EXPECT_EQ(echo.turn(scored).seats.size(), 0u);
  EXPECT_EQ(echo.outcome(scored), (Outcome{Outcome::Kind::Won, {0, 1}}));
  EXPECT_EQ(echo.outcome(chosen(one, {2, 2, 2})), (Outcome{Outcome::Kind::Drawn, {}}));
  EXPECT_EQ(echo.outcome(one), std::nullopt);
  EXPECT_TRUE(echo.moves(scored, 0).empty());
}

TEST(Echo, MovesOutsideTheRulesAreRefused) {
  const Echo echo;
  const auto start = *echo.start(3, {}, setterIs(0));
  const std::string_view long81(
      "123456789012345678901234567890123456789012345678901234567890123456789012345678901");
  for (const Bytes& bad : {Bytes{}, Bytes{0}, topicsMove({"a", "b", "c", "d"}), topicsMove({""}), topicsMove({long81}),
                           topicsMove({"same", "same"}), Bytes{1, 3, 'a', 'b'}, [] {
                             Bytes m = topicsMove({"a"});
                             m.push_back(0);
                             return m;
                           }()})
    EXPECT_FALSE(echo.play(start, 0, bad));
  const auto picking = *echo.play(start, 0, kTopics);
  for (const Bytes& bad : {optionsMove(0, {"a", "b"}), optionsMove(0, {"1", "2", "3", "4", "5", "6", "7", "8"}),
                           optionsMove(0, {"a", "a", "b"}), optionsMove(2, {"a", "b", "c"}),
                           optionsMove(Echo::kOwnTopic, {"a", "b", "c"}, ""), optionsMove(0, {"a", "", "c"})})
    EXPECT_FALSE(echo.play(picking, 1, bad));
  const auto sealed = sealedRound(3);
  const uint8_t three = 3, one = 1;
  EXPECT_FALSE(echo.play(sealed, 0, std::span(&three, 1))) << "no option 3";
  EXPECT_FALSE(echo.play(sealed, 0, Bytes{1, 1}));
  const auto once = *echo.play(sealed, 0, std::span(&one, 1));
  EXPECT_FALSE(echo.play(once, 0, std::span(&one, 1))) << "a seat's choice once";
  EXPECT_FALSE(echo.play(sealed, 3, std::span(&one, 1))) << "no seat 3";
}

TEST(Echo, StatesNotOfTheGameHaveNoTurnAndNoView) {
  const Echo echo;
  Bytes s = sealedRound(3);
  ASSERT_TRUE(Echo::view(s));
  // players, phase, options' count, the seats played (texts take any byte)
  for (const size_t at : {size_t{0}, size_t{4}, size_t{6}, size_t{7}}) {
    Bytes bad = s;
    bad[at] = 0xff;
    EXPECT_FALSE(Echo::view(bad)) << at;
    EXPECT_TRUE(echo.turn(bad).seats.empty()) << at;
  }
  s.push_back(0);
  EXPECT_FALSE(Echo::view(s));
}

TEST(Echo, AnEndingScoresTheOpenRoundFromTheRevealsHeld) {
  const Echo echo;
  const Bytes sealed = sealedRound(4); // seat 0 sets, seat 1 picks; option 2 the truth below
  // Every reveal held: as the round would score.
  EXPECT_EQ(echo.ending(sealed, std::vector{revealOf(0, 2), revealOf(1, 2), revealOf(2, 0), revealOf(3, 1)}),
            (Outcome{Outcome::Kind::Won, {0, 1}}));
  // A guesser with no reveal counts as wrong: one of three right, so the picker and the setter score.
  EXPECT_EQ(echo.ending(sealed, std::vector{revealOf(0, 2), revealOf(1, 2), revealOf(2, 0)}),
            (Outcome{Outcome::Kind::Won, {0, 1}}));
  // Seat 3 holding back, the others all right: it counts as wrong, so the picker scores; it gains nothing.
  EXPECT_EQ(echo.ending(sealed, std::vector{revealOf(0, 2), revealOf(1, 2), revealOf(2, 2)}),
            (Outcome{Outcome::Kind::Won, {0, 1}}));
  // No reveal of the picker: the revealed guesses count as right and the picker scores nothing.
  EXPECT_EQ(echo.ending(sealed, std::vector{revealOf(0, 2), revealOf(2, 0), revealOf(3, 1)}),
            (Outcome{Outcome::Kind::Drawn, {}}));
  // No reveals at all (the step of commitments open, or before it): nothing scores.
  EXPECT_EQ(echo.ending(sealed, std::vector<HeldMove>{}), (Outcome{Outcome::Kind::Drawn, {}}));
  EXPECT_EQ(echo.ending(sealed, std::vector{HeldMove{2, Action::Commit, Bytes(32, 1)}}),
            (Outcome{Outcome::Kind::Drawn, {}}));
  // A give-up scores as an ending does.
  EXPECT_EQ(echo.gaveUp(sealed, 3, std::vector{revealOf(0, 2), revealOf(1, 2), revealOf(2, 0)}),
            (Outcome{Outcome::Kind::Won, {0, 1}}));
  // Rounds already scored count.
  const Bytes second = chosen(sealed, {2, 2, 0, 1}); // round 0 scored: seats 0 and 1 one point each
  EXPECT_EQ(echo.ending(second, std::vector<HeldMove>{}), (Outcome{Outcome::Kind::Won, {0, 1}}));
}

// Three devices, one per person, playing Echo through the kit; records delivered to every device as they are sent.
struct Three {
  std::shared_ptr<const Echo> rules = std::make_shared<Echo>();
  std::vector<PlayerId> people{kAlice, kBob, kCarol};
  std::vector<Match> seat;
  std::vector<std::pair<PlayerId, Bytes>> sent;

  explicit Three(uint8_t rounds) {
    Counting random{1};
    seat.push_back(std::move(*Match::invite(rules, people, kAlice, Bytes{rounds}, seedOf(kAlice), random)));
    const Bytes invitation = seat[0].takeOutbox().front();
    for (size_t k = 1; k < 3; ++k)
      seat.push_back(std::move(*Match::open(invitation, kAlice, rules, people[k], seedOf(people[k]))));
    EXPECT_TRUE(seat[1].accept());
    EXPECT_TRUE(seat[2].accept());
    deliver();
    EXPECT_TRUE(seat[0].started());
  }
  // The outboxes of the seats in `from`, to every device, until they send nothing more.
  void deliver(const std::vector<size_t>& from = {0, 1, 2}) {
    for (bool more = true; more;) {
      more = false;
      for (size_t k : from)
        for (Bytes& b : seat[k].takeOutbox()) {
          sent.emplace_back(people[k], b);
          for (Match& m : seat)
            m.receive(people[k], b);
          more = true;
        }
    }
  }
  Echo::View view() { return Echo::view(seat[0].state()).value(); }
};

TEST(Echo, ThreeDevicesPlayRoundsThroughTheKit) {
  Three t(3);
  std::vector<uint8_t> expected{0, 0, 0};
  for (size_t round = 0; round < 3; ++round) {
    const Echo::View v = t.view();
    ASSERT_EQ(v.round, round);
    ASSERT_TRUE(t.seat[v.setter].play(kTopics));
    t.deliver();
    ASSERT_TRUE(t.seat[v.picker].play(kOptions));
    t.deliver();
    // The truth is option 2; the seat after the picker guesses right, the other wrong: the picker and the setter
    // score.
    for (Seat k = 0; k < 3; ++k) {
      ASSERT_EQ(t.seat[k].due(), Due::Commit);
      const uint8_t choice = k == v.picker || k == (v.picker + 1) % 3 ? 2 : 0;
      ASSERT_TRUE(t.seat[k].commit(std::span(&choice, 1)));
    }
    t.deliver();
    for (Seat k = 0; k < 3; ++k)
      ASSERT_TRUE(t.seat[k].reveal());
    t.deliver();
    ++expected[v.setter];
    ++expected[v.picker];
    for (Match& m : t.seat)
      EXPECT_EQ(Echo::view(m.state()).value().points, expected);
    if (round < 2) {
      EXPECT_EQ(t.view().setter, v.picker);
    }
  }
  for (Match& m : t.seat)
    EXPECT_EQ(m.outcome(), (Outcome{Outcome::Kind::Drawn, {}})) << "two points each";
}

TEST(Echo, AnEndingWhenThePickerHoldsBackItsRevealScoresThePickerNothing) {
  // The guessers reveal, the picker does not; the two guessers end the match. Every revealed guess counts as right,
  // so the picker gains nothing by holding back once it has seen the guesses.
  Three t(2);
  const Echo::View v = t.view();
  ASSERT_TRUE(t.seat[v.setter].play(kTopics));
  t.deliver();
  ASSERT_TRUE(t.seat[v.picker].play(kOptions));
  t.deliver();
  for (Seat k = 0; k < 3; ++k) {
    const uint8_t choice = k == v.picker || k == v.setter ? 2 : 0; // one guess right: the picker would score
    ASSERT_TRUE(t.seat[k].commit(std::span(&choice, 1)));
  }
  t.deliver();
  // The picker's reveal, made before its device hears the ending, is not sent yet.
  ASSERT_TRUE(t.seat[v.picker].reveal());
  std::vector<size_t> guessers;
  for (Seat k = 0; k < 3; ++k) {
    if (k == v.picker)
      continue;
    guessers.push_back(k);
    ASSERT_TRUE(t.seat[k].reveal());
    ASSERT_TRUE(t.seat[k].end());
  }
  t.deliver(guessers);
  for (const size_t k : guessers)
    EXPECT_EQ(t.seat[k].outcome(), (Outcome{Outcome::Kind::Drawn, {}}));
  // Its reveal arriving late is then counted: the picker and the setter score, and win.
  t.deliver();
  Outcome won{Outcome::Kind::Won, {v.setter, v.picker}};
  std::sort(won.seats.begin(), won.seats.end());
  for (Match& m : t.seat)
    EXPECT_EQ(m.outcome(), won);
}

} // namespace
} // namespace pp::play
