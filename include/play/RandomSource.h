#pragma once

// The random source (pp-specs programs/play PL010; docs/KIT.md): the port that gives an invitation's nonce, the only
// thing the kit draws (every secret is derived from the person's seed: play/Seed.h). A product binds it to a source of
// random bytes; the kit never asks the system itself.

#include <cstdint>
#include <span>

namespace pp::play {

class RandomSource {
public:
  virtual ~RandomSource() = default;
  virtual void fill(std::span<uint8_t> out) = 0;
};

} // namespace pp::play
