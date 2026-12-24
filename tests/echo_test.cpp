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
#include <set>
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
  const std::string_view long81("123456789012345678901234567890123456789012345678901234567890123456789012345678901");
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

TEST(Echo, ItsLongestMatchEndsBeforeTheKitsLongest) {
  // 64 rounds, the most the options allow, of four steps each (pp-specs PL017, amended 2026-12-24: the turn has at most
  // limit::kTurnSteps steps in a match). Seats do not lengthen it: a step holds every seat's move.
  Three t(64);
  for (size_t round = 0; round < 64; ++round) {
    const Echo::View v = t.view();
    ASSERT_TRUE(t.seat[v.setter].play(kTopics));
    t.deliver();
    ASSERT_TRUE(t.seat[v.picker].play(kOptions));
    t.deliver();
    const uint8_t choice = 1;
    for (Seat k = 0; k < 3; ++k)
      ASSERT_TRUE(t.seat[k].commit(std::span(&choice, 1)));
    t.deliver();
    for (Seat k = 0; k < 3; ++k)
      ASSERT_TRUE(t.seat[k].reveal());
    t.deliver();
  }
  for (Match& m : t.seat) {
    EXPECT_TRUE(m.outcome());
    EXPECT_EQ(m.length(), 1u + 64 * 4);
    EXPECT_LT(m.length(), limit::kTurnSteps);
  }
}

TEST(Echo, OffersAtEveryStepDoNotKeepItsLongestMatchFromEnding) {
  // The longest match again, with seat 0 offering a draw before every step and seat 1 accepting each offer, which does
  // not complete it: seat 0's offers stop at its 16 indices outside the turn, 2 each, and the match ends where its rules
  // say (pp-specs PL017, amended 2026-12-24).
  Three t(64);
  size_t offers = 0;
  const auto offerAndAccept = [&] {
    if (!t.seat[0].offerDraw())
      return;
    ++offers;
    t.deliver();
    ASSERT_TRUE(t.seat[1].acceptDraw());
    t.deliver();
  };
  for (size_t round = 0; round < 64; ++round) {
    const Echo::View v = t.view();
    offerAndAccept();
    ASSERT_TRUE(t.seat[v.setter].play(kTopics));
    t.deliver();
    offerAndAccept();
    ASSERT_TRUE(t.seat[v.picker].play(kOptions));
    t.deliver();
    offerAndAccept();
    const uint8_t choice = 1;
    for (Seat k = 0; k < 3; ++k)
      ASSERT_TRUE(t.seat[k].commit(std::span(&choice, 1)));
    t.deliver();
    offerAndAccept();
    for (Seat k = 0; k < 3; ++k)
      ASSERT_TRUE(t.seat[k].reveal());
    t.deliver();
  }
  EXPECT_EQ(offers, limit::kAsidePerSeat / 2);
  for (Match& m : t.seat) {
    // The rules' own end: every seat guessed alike, a tie, after the last round's reveals.
    ASSERT_TRUE(m.outcome());
    EXPECT_EQ(m.length(), 1u + 64 * 4 + limit::kAsidePerSeat);
    EXPECT_EQ(Echo::view(m.state())->round, 64u);
  }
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

// A second commitment of the same seat for the same step, as a seat that does not follow the kit makes it: the
// record `real` with another commitment in its place.
Bytes forged(const Bytes& real, uint8_t fill) {
  Move m = std::get<Move>(*decode(real));
  m.payload.assign(limit::kSecretBytes, fill);
  return *encode(m);
}

// Two rounds: round 0 played honestly (the setter and the picker score), then round 1's topics,
// options and commitments, with `choices` by seat (the picker's is the truth).
struct DoubledRound {
  Three t{2};
  Seat firstSetter = 0, firstPicker = 0;
  Echo::View v;
  std::vector<Bytes> commits; // round 1's commitment records, by seat

  explicit DoubledRound(const std::vector<uint8_t>& choicesByRole) {
    const Echo::View first = t.view();
    firstSetter = first.setter;
    firstPicker = first.picker;
    play(first, {2, 2, 0}); // picker 2, the seat after it right, the setter wrong
    for (Seat k = 0; k < 3; ++k)
      EXPECT_TRUE(t.seat[k].reveal());
    t.deliver();
    v = t.view();
    EXPECT_EQ(v.round, 1u);
    play(v, choicesByRole);
  }
  // Topics, options and every seat's commitment; choicesByRole: the picker's, the next seat's, the setter's.
  void play(const Echo::View& r, const std::vector<uint8_t>& choicesByRole) {
    EXPECT_TRUE(t.seat[r.setter].play(kTopics));
    t.deliver();
    EXPECT_TRUE(t.seat[r.picker].play(kOptions));
    t.deliver();
    const size_t before = t.sent.size();
    for (Seat k = 0; k < 3; ++k) {
      const uint8_t choice = k == r.picker             ? choicesByRole[0]
                             : k == (r.picker + 1) % 3 ? choicesByRole[1]
                                                       : choicesByRole[2];
      EXPECT_TRUE(t.seat[k].commit(std::span(&choice, 1)));
    }
    t.deliver();
    commits.assign(3, {});
    for (size_t i = before; i < t.sent.size(); ++i) {
      const Move m = std::get<Move>(*decode(t.sent[i].second));
      if (m.action == Action::Commit)
        commits[m.seat] = t.sent[i].second;
    }
  }
  // `seat` commits again, given to every device; whether its second step of commitments has the lower hash.
  bool double_(Seat seat, uint8_t fill) {
    const Bytes second = forged(commits[seat], fill);
    std::vector<MoveHash> one, two;
    for (Seat k = 0; k < 3; ++k) {
      one.push_back(moveHashOf(commits[k]));
      two.push_back(moveHashOf(k == seat ? second : commits[k]));
    }
    t.sent.emplace_back(t.people[seat], second);
    for (Match& m : t.seat)
      for (int pass = 0; pass < 2; ++pass)
        for (const auto& [from, b] : t.sent)
          m.receive(from, b);
    return stepHashOf(two) < stepHashOf(one);
  }
};

Outcome wonBy(std::vector<Seat> seats) {
  std::sort(seats.begin(), seats.end());
  return Outcome{Outcome::Kind::Won, seats};
}

TEST(Echo, APickerThatCommitsAgainAfterTheGuessesAreRevealedGainsNothing) {
  // Round 1: the picker's truth 2, the next seat guesses 2 (right), the setter 0 (wrong): honestly the picker and the
  // setter would score. The guessers reveal; the picker, having seen them, commits again. The match ends as the
  // picker's give-up (pp-specs PL016), which Echo scores as an ending: no reveal of the picker, so every revealed guess
  // counts as right and the picker scores nothing for the round; the points of round 0 decide.
  std::set<bool> orders;
  for (uint8_t fill = 1; fill <= 12; ++fill) {
    DoubledRound d({2, 2, 0});
    for (Seat k = 0; k < 3; ++k) {
      if (k != d.v.picker) {
        ASSERT_TRUE(d.t.seat[k].reveal());
      }
    }
    d.t.deliver();
    orders.insert(d.double_(d.v.picker, fill));
    for (Match& m : d.t.seat)
      EXPECT_EQ(m.outcome(), wonBy({d.firstSetter, d.firstPicker})) << "round 0's points alone";
  }
  EXPECT_EQ(orders.size(), 2u) << "the second step both lower and higher";
}

TEST(Echo, ASeatThatGivesUpIsNotAmongTheWinners) {
  // Of the other seats, those with the most points win (pp-specs PL015). Points after round 0 with three seats: seats 0 and 1
  // one each, seat 2 none.
  const Echo echo;
  const Bytes after = chosen(sealedRound(3), {2, 2, 0});
  ASSERT_EQ(pointsOf(after), (std::vector<uint8_t>{1, 1, 0}));
  const std::vector<HeldMove> none;
  EXPECT_EQ(echo.ending(after, none), wonBy({0, 1}));
  // A seat in the lead cannot end the match alone to win it.
  EXPECT_EQ(echo.gaveUp(after, 0, none), wonBy({1}));
  // A trailing seat that quits leaves the others' result as it was.
  EXPECT_EQ(echo.gaveUp(after, 2, none), wonBy({0, 1}));
  // All level: an ending is a draw; a give-up hands the others the match.
  const Bytes level = chosen(sealedRound(3), {2, 2, 2});
  EXPECT_EQ(echo.ending(level, none), (Outcome{Outcome::Kind::Drawn, {}}));
  EXPECT_EQ(echo.gaveUp(level, 1, none), wonBy({0, 2}));
  // The open round still scores from the reveals held, the giver's included.
  const Bytes sealed = sealedRound(4);
  EXPECT_EQ(echo.gaveUp(sealed, 1, std::vector{revealOf(0, 2), revealOf(1, 2), revealOf(2, 0)}), wonBy({0}))
      << "the picker scores and gave up: the setter wins";
}

TEST(Echo, ThePickerLeftAloneClosesTheMatchByGivingUp) {
  // Three seats, both guessers gone after round 0 scored the setter and the picker; in round 1 the picker alone cannot
  // end the match (an ending needs two), so it gives up, and round 0's points stand.
  DoubledRound d({2, 2, 0});
  ASSERT_TRUE(d.t.seat[d.v.picker].giveUp());
  d.t.deliver();
  for (Match& m : d.t.seat)
    EXPECT_EQ(m.outcome(), wonBy({d.firstSetter, d.firstPicker}));
}

TEST(Echo, AGiveUpAndAnEndingAtOneIndexScoreTheGiveUp) {
  // Round 1, by role picker 2, the next seat 2, the setter 0. The setter (round 0's picker, one point) gives up
  // before hearing the others, who reveal and end at the same index. The open round scores from their reveals: the
  // next seat right, the setter with no reveal wrong, so the picker and the setter score, and the setter leads with
  // two points. The give-up counts, in either order: of the other seats, level on one point each, both win.
  DoubledRound d({2, 2, 0});
  const Seat giver = d.v.setter;
  ASSERT_EQ(giver, d.firstPicker);
  ASSERT_TRUE(d.t.seat[giver].giveUp());
  std::vector<size_t> others;
  for (Seat k = 0; k < 3; ++k) {
    if (k == giver)
      continue;
    others.push_back(k);
    ASSERT_TRUE(d.t.seat[k].reveal());
    ASSERT_TRUE(d.t.seat[k].end());
  }
  d.t.deliver(others);
  d.t.deliver();
  for (Match& m : d.t.seat)
    EXPECT_EQ(m.outcome(), wonBy({d.v.picker, d.firstSetter})) << "an ending alone would have the setter win";
}

TEST(Echo, AGuesserThatCommitsAgainAfterTheRevealsCountsAsWrong) {
  // Round 1: every seat chooses 2, so honestly all are right and nobody scores. The picker and the setter reveal; the
  // third seat, having seen them, commits again. It counts as wrong: one of two right, so the picker and the setter
  // score.
  std::set<bool> orders;
  for (uint8_t fill = 1; fill <= 12; ++fill) {
    DoubledRound d({2, 2, 2});
    const Seat third = static_cast<Seat>((d.v.picker + 1) % 3);
    for (Seat k = 0; k < 3; ++k) {
      if (k != third) {
        ASSERT_TRUE(d.t.seat[k].reveal());
      }
    }
    d.t.deliver();
    orders.insert(d.double_(third, fill));
    // Points: round 0's setter and picker one each; round 1's setter (round 0's picker) and picker one more each.
    for (Match& m : d.t.seat)
      EXPECT_EQ(m.outcome(), wonBy({d.v.setter})) << "round 1's setter has two points";
  }
  EXPECT_EQ(orders.size(), 2u);
}

} // namespace
} // namespace pp::play
