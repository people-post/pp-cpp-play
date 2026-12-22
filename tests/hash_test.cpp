// Labelled hashes (docs/FORMAT.md): SHA-256 of the label's bytes, then each part, as one message.

#include "play/Hash.h"

#include <gtest/gtest.h>

#include <string>

namespace pp::play {
namespace {

std::string hex(const Digest& d) {
  static constexpr char k[] = "0123456789abcdef";
  std::string s;
  for (uint8_t b : d) {
    s.push_back(k[b >> 4]);
    s.push_back(k[b & 15]);
  }
  return s;
}

std::span<const uint8_t> bytesOf(std::string_view s) {
  return {reinterpret_cast<const uint8_t*>(s.data()), s.size()};
}

TEST(Hash, ALabelledHashIsTheSha256OfTheLabelThenTheParts) {
  // SHA-256("pp-play-state-v1" "abc"), computed outside the kit.
  EXPECT_EQ(hex(labelledHash(label::kState, {bytesOf("abc")})),
            "30365ca12a52c6548292227fab02ce68639845a82aeff086d3fd662c68468169");
  // Parts are joined with nothing between them: how the parts are cut does not matter, only their bytes.
  EXPECT_EQ(labelledHash(label::kState, {bytesOf("a"), bytesOf("bc")}), labelledHash(label::kState, {bytesOf("abc")}));
  EXPECT_NE(labelledHash(label::kMove, {bytesOf("abc")}), labelledHash(label::kState, {bytesOf("abc")}));
}

} // namespace
} // namespace pp::play
