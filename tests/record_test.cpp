// The bytes of a match (docs/FORMAT.md): each record's exact bytes and hashes, round trips, and every way bytes are
// refused. The expected bytes were written out by hand from the format, independently of the encoder.

#include "play/Record.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace pp::play {
namespace {

Bytes fromHex(const std::string& hex) {
  Bytes out;
  for (size_t i = 0; i + 1 < hex.size(); i += 2) {
    out.push_back(static_cast<uint8_t>(std::stoi(hex.substr(i, 2), nullptr, 16)));
  }
  return out;
}

Digest digestFromHex(const std::string& hex) {
  Digest d{};
  const Bytes b = fromHex(hex);
  std::copy(b.begin(), b.end(), d.begin());
  return d;
}

Digest counting() {
  Digest d{};
  for (size_t i = 0; i < d.size(); ++i)
    d[i] = static_cast<uint8_t>(i);
  return d;
}

Invitation anInvitation() {
  Invitation inv;
  inv.game = "four-in-a-row";
  inv.rules = 1;
  inv.players = {PlayerId{"alice"}, PlayerId{"bob"}};
  inv.inviter = 0;
  inv.start = startCommitment(counting());
  for (size_t i = 0; i < inv.nonce.size(); ++i)
    inv.nonce[i] = static_cast<uint8_t>(32 + i);
  return inv;
}

// version 1, kind 1, "four-in-a-row", rules 1, no options, players alice and bob, inviter 0, the start commitment,
// the nonce (bytes 32 to 63).
const char* kInvitationHex =
    "0101000000000000000d666f75722d696e2d612d726f7700000001000000000000000000000000000000020000000000000005616c696365"
    "0000000000000003626f6200af04339fd74df41a5e88ccc6cea904e77f8f131afe212b0c3737fafc92a6d0a3"
    "202122232425262728292a2b2c2d2e2f303132333435363738393a3b3c3d3e3f";
const char* kMatchIdHex = "1423f6065eb072bc3d975d8c4d79ab59aa30c6b22d15c8e15ad6920d103c4498";

TEST(Record, AnInvitationsBytesAndItsMatchId) {
  const auto bytes = encode(anInvitation());
  ASSERT_TRUE(bytes) << bytes.error().message;
  EXPECT_EQ(*bytes, fromHex(kInvitationHex));
  EXPECT_EQ(matchIdOf(*bytes).bytes, digestFromHex(kMatchIdHex));
  EXPECT_EQ(anInvitation().start, digestFromHex("af04339fd74df41a5e88ccc6cea904e77f8f131afe212b0c3737fafc92a6d0a3"));
}

TEST(Record, AnAcceptancesBytes) {
  Acceptance acc;
  acc.match.bytes = digestFromHex(kMatchIdHex);
  acc.seat = 1;
  acc.secret.fill(0xAB);
  const auto bytes = encode(acc);
  ASSERT_TRUE(bytes);
  // version 1, kind 2, the match, seat 1, the secret.
  EXPECT_EQ(*bytes, fromHex(std::string("0102") + kMatchIdHex + "01" +
                            "abababababababababababababababababababababababababababababababab"));
  EXPECT_EQ(acceptanceHashOf(*bytes),
            digestFromHex("2df6287c35d76b02dbd5679d5d4835dccd8a1a1e1f638af99fdc1ee35b91af58"));
}

TEST(Record, AMovesBytesAndItsHash) {
  Move move;
  move.match.bytes = digestFromHex(kMatchIdHex);
  move.index = 0;
  move.previous.bytes = digestFromHex(kMatchIdHex); // at index 0, the match's id
  move.seat = 0;
  move.action = Action::Reveal;
  const Digest secret = counting();
  move.payload.assign(secret.begin(), secret.end());
  const auto bytes = encode(move);
  ASSERT_TRUE(bytes);
  EXPECT_EQ(*bytes,
            fromHex(std::string("0103") + kMatchIdHex + "0000000000000000" + kMatchIdHex + "00" + std::string(64, '0') +
                    "03" + "0000000000000020" + "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"));
  EXPECT_EQ(moveHashOf(*bytes).bytes,
            digestFromHex("46b4b8886db2e150e7540b4d87bba95f220c9f4a53c2d934be2283e77a5d1b47"));
}

TEST(Record, AnEndMovesBytesAndItsHash) {
  // An end move names no seats: its payload is empty (pp-specs PL014, amended).
  Move move;
  move.match.bytes = digestFromHex(kMatchIdHex);
  move.index = 5;
  move.previous.bytes.fill(0x11);
  move.seat = 2;
  move.state.bytes.fill(0x22);
  move.action = Action::End;
  const auto bytes = encode(move);
  ASSERT_TRUE(bytes);
  EXPECT_EQ(*bytes, fromHex(std::string("0103") + kMatchIdHex + "0000000000000005" + std::string(64, '1') + "02" +
                            std::string(64, '2') + "07" + "0000000000000000"));
  EXPECT_EQ(moveHashOf(*bytes).bytes,
            digestFromHex("f34e8f21687e918844e5f163e7f9cfec3dca03f5378d984a23e3838c0b0ab3e2"));
}

TEST(Record, AStepsHash) {
  // A step of one hashes as its move; a step of more as the label over its moves' hashes in seat order.
  MoveHash a, b;
  a.bytes.fill(1);
  b.bytes.fill(2);
  EXPECT_EQ(stepHashOf(std::vector<MoveHash>{a}), a);
  EXPECT_EQ(stepHashOf(std::vector<MoveHash>{a, b}).bytes,
            digestFromHex("c10bd9a705cf2e2b828f666dbe1ad63f8e54bf66b8d15e2d4ee69e3fb0507660"));
}

TEST(Record, WhatIsEncodedDecodesTheSame) {
  Move move;
  move.match.bytes.fill(7);
  move.index = 123456789;
  move.previous.bytes.fill(8);
  move.seat = 3;
  move.state.bytes.fill(9);
  move.action = Action::Play;
  move.payload = {1, 2, 3};
  Acceptance acc;
  acc.match.bytes.fill(1);
  acc.seat = 2;
  acc.secret.fill(3);
  Invitation inv = anInvitation();
  inv.options = {4, 5};
  inv.players.push_back(PlayerId{"carol"});
  inv.inviter = 2;
  for (const Record& r : {Record{inv}, Record{acc}, Record{move}}) {
    const auto bytes = encode(r);
    ASSERT_TRUE(bytes);
    const auto back = decode(*bytes);
    ASSERT_TRUE(back) << back.error().message;
    EXPECT_EQ(*back, r);
  }
}

int32_t faultOf(const Bytes& bytes) {
  const auto r = decode(bytes);
  return r ? 0 : r.error().code;
}

TEST(Record, BytesThatAreNotOneWholeRecordAreRefused) {
  const Bytes good = *encode(anInvitation());
  for (size_t n = 0; n < good.size(); ++n) {
    EXPECT_FALSE(decode(std::span(good.data(), n))) << "cut at " << n;
  }
  Bytes longer = good;
  longer.push_back(0);
  EXPECT_EQ(faultOf(longer), static_cast<int32_t>(RecordFault::Malformed));

  Bytes version = good;
  version[0] = 2;
  EXPECT_EQ(faultOf(version), static_cast<int32_t>(RecordFault::UnknownVersion));
  Bytes kind = good;
  kind[1] = 9;
  EXPECT_EQ(faultOf(kind), static_cast<int32_t>(RecordFault::UnknownKind));

  EXPECT_EQ(faultOf(Bytes(limit::kRecordBytes + 1, 0)), static_cast<int32_t>(RecordFault::TooLarge));
}

TEST(Record, ValuesOutsideTheLimitsAreNeitherEncodedNorDecoded) {
  auto refused = [](Invitation inv) {
    const auto r = encode(inv);
    return !r && r.error().code == static_cast<int32_t>(RecordFault::OutOfLimits);
  };
  Invitation inv = anInvitation();
  inv.game = "Four"; // capitals
  EXPECT_TRUE(refused(inv));
  inv = anInvitation();
  inv.game = std::string(limit::kGameBytes + 1, 'a');
  EXPECT_TRUE(refused(inv));
  inv = anInvitation();
  inv.rules = 0;
  EXPECT_TRUE(refused(inv));
  inv = anInvitation();
  inv.options.assign(limit::kOptionsBytes + 1, 0);
  EXPECT_TRUE(refused(inv));
  inv = anInvitation();
  inv.players = {PlayerId{"alice"}};
  EXPECT_TRUE(refused(inv));
  inv = anInvitation();
  inv.players = {PlayerId{"alice"}, PlayerId{"alice"}};
  EXPECT_TRUE(refused(inv));
  inv = anInvitation();
  inv.players[1].value.assign(limit::kPlayerIdBytes + 1, 'b');
  EXPECT_TRUE(refused(inv));
  inv = anInvitation();
  inv.inviter = 2;
  EXPECT_TRUE(refused(inv));

  Move move;
  move.action = Action::Commit;
  move.payload.assign(31, 0); // a commitment is 32 bytes
  EXPECT_FALSE(encode(move));
  move.action = Action::GiveUp;
  move.payload = {1}; // empty
  EXPECT_FALSE(encode(move));
  move.action = Action::End;
  move.payload = {1}; // empty: an end move names no seats (pp-specs PL014)
  EXPECT_FALSE(encode(move));
  move.action = Action::Play;
  move.payload.assign(limit::kPayloadBytes + 1, 0);
  EXPECT_FALSE(encode(move));

  // The decoder refuses the same: a move with an action no version-1 record has.
  Move good;
  Bytes bytes = *encode(good);
  bytes[2 + 32 + 8 + 32 + 1 + 32] = 8; // the action
  EXPECT_EQ(faultOf(bytes), static_cast<int32_t>(RecordFault::OutOfLimits));
  // And an invitation whose inviter is not one of its seats.
  Bytes invBytes = *encode(anInvitation());
  invBytes[invBytes.size() - 65] = 2; // the inviter, before the 32-byte commitment and the 32-byte nonce
  EXPECT_EQ(faultOf(invBytes), static_cast<int32_t>(RecordFault::OutOfLimits));
}

} // namespace
} // namespace pp::play
