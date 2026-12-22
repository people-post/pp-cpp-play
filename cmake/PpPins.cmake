# pp-cpp-play's pin list: the people-post libraries it builds against, at one release tag each (pp-specs
# cpp-source-layout CS016). A build that pinned one of these first keeps its own tag; -D<PREFIX>_GIT_TAG=… overrides
# one tag, -D<PREFIX>_SOURCE_DIR=… one library's source, -DPP_SIBLINGS_DIR=.. all of them.

include(PpFetchPin)

#      repo           tag             used by
pp_pin(pp-cpp-common  TAG v1.14.1)    # Error / Roe, the binary wire profile (Serialize.hpp), pp_fuzz_target
pp_pin(pp-cpp-crypto  TAG v2.2.0)     # SHA-256 (crypto/Sha256.h, v2.2.0 or newer)
