// Uses pp-cpp-play the way a project outside pp would: encodes an invitation and decodes it back.

#include "play/Record.h"

#include <cstdio>

int main() {
  pp::play::Invitation inv;
  inv.game = "four-in-a-row";
  inv.rules = 1;
  inv.players = {pp::play::PlayerId{"a"}, pp::play::PlayerId{"b"}};
  const auto bytes = pp::play::encode(inv);
  if (!bytes || !pp::play::decode(*bytes)) {
    return 1;
  }
  std::printf("an invitation of %zu bytes\n", bytes->size());
  return 0;
}
