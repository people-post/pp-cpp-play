// A record a carrier brings (play/Record.h, docs/FORMAT.md): any bytes either decode to a record whose encoding is
// those same bytes, or are refused.

#include "play/Record.h"

#include <cstddef>
#include <cstdint>
#include <algorithm>
#include <cstdlib>
#include <span>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  using namespace pp::play;
  const auto record = decode(std::span(data, size));
  if (!record) {
    return 0;
  }
  // One encoding per value: what decoded encodes back to the same bytes, so every player hashes the same.
  const auto again = encode(*record);
  if (!again || again->size() != size || !std::equal(again->begin(), again->end(), data)) {
    std::abort();
  }
  return 0;
}
