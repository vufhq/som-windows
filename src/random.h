#pragma once
#include <cstdint>
#include <intrin.h>

namespace som {

// SplitMix64: the same numbers for the same seed, so a day's picks hold all day, and are the same
// ones the Mac makes.
class SeededRandom {
public:
  explicit SeededRandom(uint64_t seed) : state_(seed) {}
  uint64_t Next() {
    state_ += 0x9E3779B97F4A7C15ull;
    uint64_t mixed = state_;
    mixed = (mixed ^ (mixed >> 30)) * 0xBF58476D1CE4E5B9ull;
    mixed = (mixed ^ (mixed >> 27)) * 0x94D049BB133111EBull;
    return mixed ^ (mixed >> 31);
  }
  // 0 ..< bound, the way Swift's Int.random(in:using:) gets there on a 64-bit Mac.
  uint64_t Below(uint64_t bound) {
    uint64_t high, low = _umul128(Next(), bound, &high);
    if (low < bound) {
      const uint64_t least = (0 - bound) % bound;
      while (low < least) low = _umul128(Next(), bound, &high);
    }
    return high;
  }

private:
  uint64_t state_;
};

} // namespace som
