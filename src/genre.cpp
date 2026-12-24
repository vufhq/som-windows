#include "genre.h"
#include <algorithm>
#include "text.h"

namespace som {

const std::vector<MusicGenre>& MusicGenre::All() {
  static const std::vector<MusicGenre> all = {
      {18, "Hip-Hop/Rap", {"Hip-Hop", "Rap", "Underground Rap", "Alternative Rap", "Trap"}, {0x5B2BE0, 0x1B0F45}},
      {14, "Pop", {"Adult Contemporary", "Teen Pop", "Pop/Rock"}, {0xE0408A, 0x3A0F2A}},
      {15, "R&B/Soul", {"R&B", "Soul", "Contemporary R&B", "Neo-Soul"}, {0xC9752E, 0x3A1E0C}},
      {20, "Alternative", {"Indie Rock", "Indie Pop", "Punk", "New Wave"}, {0x2F9E8F, 0x0C2E2A}},
      {21, "Rock", {"Hard Rock", "Classic Rock", "Prog-Rock/Art Rock"}, {0xB8352F, 0x3A0E0C}},
      {7, "Electronic", {"Electronica", "Ambient", "Techno", "Downtempo"}, {0x2C6BE0, 0x0D1F45}},
      {17, "Dance", {"House", "EDM"}, {0x8E3BE0, 0x2A0F45}},
      {6, "Country", {"Contemporary Country", "Bluegrass", "Americana"}, {0xB08A2E, 0x33280C}},
      {12, "Latin", {"Urbano latino", "Latin Urban", "Pop Latino", "Reggaeton"}, {0xE0662B, 0x45180B}},
      {51, "K-Pop", {}, {0xE04FC0, 0x45103A}},
      {10, "Singer/Songwriter", {"Alternative Folk", "Folk", "Folk-Rock"}, {0x7A8F3A, 0x222A0F}},
      {11, "Jazz", {"Vocal Jazz", "Contemporary Jazz", "Bebop"}, {0x3A7FB0, 0x0F2333}},
      {1153, "Metal", {"Heavy Metal", "Death Metal/Black Metal"}, {0x5E5E66, 0x18181C}},
      {24, "Reggae", {"Modern Dancehall", "Dancehall", "Roots Reggae"}, {0x3A9E4F, 0x0F2E16}},
      {5, "Classical", {"Classical Crossover", "Opera", "Orchestral"}, {0x9E8A6A, 0x2E281E}},
      {16, "Soundtrack", {"Musicals", "Original Score"}, {0x6A5FB0, 0x1E1B33}},
  };
  return all;
}

const MusicGenre* MusicGenre::Matching(const std::string& name) {
  const std::string key = text::Lower(name);
  for (const MusicGenre& g : All())
    if (text::Lower(g.name) == key || std::any_of(g.aliases.begin(), g.aliases.end(), [&](const std::string& a) { return text::Lower(a) == key; })) return &g;
  return nullptr;
}

const MusicGenre* MusicGenre::With(int id) {
  for (const MusicGenre& g : All()) if (g.id == id) return &g;
  return nullptr;
}

} // namespace som
