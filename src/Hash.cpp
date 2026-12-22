#include "play/Hash.h"

#include "crypto/Sha256.h"

namespace pp::play {

Digest labelledHash(std::string_view label, std::initializer_list<std::span<const uint8_t>> parts) {
  crypto::Sha256 hasher;
  hasher.Update(std::span(reinterpret_cast<const uint8_t*>(label.data()), label.size()));
  for (const auto part : parts) {
    hasher.Update(part);
  }
  return hasher.Final();
}

} // namespace pp::play
