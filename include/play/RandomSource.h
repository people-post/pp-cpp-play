#pragma once

// The random source (pp-specs programs/play PL007; docs/KIT.md): the port that gives the bytes of every secret this
// device commits to. A product binds it to a source of random bytes fit for secrets; the kit never asks the system
// itself.

#include <cstdint>
#include <span>

namespace pp::play {

class RandomSource {
public:
  virtual ~RandomSource() = default;
  virtual void fill(std::span<uint8_t> out) = 0;
};

} // namespace pp::play
