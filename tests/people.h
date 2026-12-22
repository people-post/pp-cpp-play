#pragma once

// The tests' people and their seeds, and a random source that counts: shared by the unit tests and the fuzz targets.

#include "play/RandomSource.h"
#include "play/Record.h"
#include "play/Seed.h"

#include <cstdint>
#include <span>

namespace pp::play::testing {

class Counting : public RandomSource {
public:
  explicit Counting(uint8_t first) : next_(first) {}
  void fill(std::span<uint8_t> out) override {
    for (uint8_t& b : out)
      b = next_++;
  }

private:
  uint8_t next_;
};

inline const PlayerId kAlice{"alice"}, kBob{"bob"};

// A person's seed (play/Seed.h): the same on every device of theirs. `variant` gives the tests other seeds, so other
// secrets, for the same people.
inline Seed seedOf(const PlayerId& person, uint8_t variant = 0) {
  Seed seed;
  for (size_t i = 0; i < seed.bytes.size(); ++i)
    seed.bytes[i] = static_cast<uint8_t>(person.value[i % person.value.size()] + i * 7 + variant * 31);
  return seed;
}

} // namespace pp::play::testing
