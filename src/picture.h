#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace som {

// A decoded picture: straight (not premultiplied) RGBA, top row first.
struct Picture {
  int width = 0, height = 0;
  std::vector<uint8_t> rgba;

  // From JPEG, PNG or anything else Windows reads. Covers are shown square, so a picture that isn't
  // keeps its middle; one larger than `maxSide` is scaled down. Slow: call it on a worker.
  static std::optional<Picture> Decode(const std::string& bytes, int maxSide);
};

} // namespace som
