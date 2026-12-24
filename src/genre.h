#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace som {

// A genre Explore offers, with the iTunes ID its chart is published under.
struct MusicGenre {
  int id;
  std::string name;
  std::vector<std::string> aliases; // other primaryGenreName values that mean this genre
  uint32_t hues[2];                 // for its card, as 0xRRGGBB

  static const std::vector<MusicGenre>& All();
  static const MusicGenre* Matching(const std::string& name);
  static const MusicGenre* With(int id);
};

} // namespace som
