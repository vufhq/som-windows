#pragma once
#include <array>

namespace som {

// The demo catalogue, the same four songs as the website. Playback is by YouTube video id through
// the official player; the songs belong to their rights holders and are not hosted by som.
struct Track {
  const char* id;
  const char* title;
  const char* artist;
  const char* collection;
  int duration; // seconds, until the player reports the real value
};

inline constexpr std::array<Track, 4> kTracks = {{
  {"vcuKL9dckt0", "Body Dangerous", "Loe Shimmy", "night drive", 106},
  {"ndrlynZUP-g", "butterflies.", "Brent Faiyaz", "soft focus", 248},
  {"z8Kr_aFB6Ww", "Hold On", "The Internet", "untitled_04", 247},
  {"QIPPRSu2e9Q", "Yebba's Heartbreak", "Drake", "archive", 214},
}};

inline int TrackIndex(const char* id) {
  for (int i = 0; i < (int)kTracks.size(); ++i) {
    const char* a = kTracks[i].id;
    const char* b = id;
    while (*a && *a == *b) { ++a; ++b; }
    if (!*a && !*b) return i;
  }
  return -1;
}

} // namespace som
