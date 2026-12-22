#include "play/Seed.h"

#include "crypto/Hmac.h"

namespace pp::play {
namespace {

// HMAC-SHA-256 under the seed of the label, the purpose, then each part (docs/FORMAT.md § Secrets). The parts are
// joined with no lengths: that is unambiguous only because, within a purpose, every part but the last has a fixed
// size. A purpose with a variable-length part before the last would need its length in front of it.
Digest derive(const Seed& seed, Purpose purpose, std::initializer_list<std::span<const uint8_t>> parts) {
  Bytes data(label::kDerive.begin(), label::kDerive.end());
  data.push_back(static_cast<uint8_t>(purpose));
  for (const auto part : parts)
    data.insert(data.end(), part.begin(), part.end());
  return crypto::HmacSha256::Compute(seed.bytes, data);
}

std::array<uint8_t, 8> be64(uint64_t v) {
  std::array<uint8_t, 8> out{};
  for (int i = 7; i >= 0; --i) {
    out[static_cast<size_t>(i)] = static_cast<uint8_t>(v);
    v >>= 8;
  }
  return out;
}

} // namespace

Digest startSecret(const Seed& seed, const Digest& nonce) {
  return derive(seed, Purpose::Start, {nonce});
}

Digest acceptanceSecret(const Seed& seed, const MatchId& match, Seat seat) {
  return derive(seed, Purpose::Acceptance, {match.bytes, std::span(&seat, 1)});
}

Digest exchangeSecret(const Seed& seed, const MatchId& match, uint64_t exchange, const MoveHash& previous, Seat seat,
                      std::span<const uint8_t> choice) {
  const auto ex = be64(exchange);
  return derive(seed, Purpose::Exchange, {match.bytes, ex, previous.bytes, std::span(&seat, 1), choice});
}

} // namespace pp::play
