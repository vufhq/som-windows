#pragma once
#include "imgui.h"

// som's tokens, carried over from the website (src/index.css): near-black grounds, one ink
// (white) used at measured opacities, no accent colour. Everything is ink over black.
namespace theme {

constexpr ImU32 Rgb(int r, int g, int b, int a = 255) { return IM_COL32(r, g, b, a); }

inline constexpr ImU32 kBg = Rgb(5, 5, 5);          // --bg
inline constexpr ImU32 kSurface = Rgb(11, 11, 11);  // --surface
inline constexpr ImU32 kSurface2 = Rgb(17, 17, 17); // --surface-2
inline constexpr ImU32 kOnInk = Rgb(5, 5, 5);       // text on a white fill

// rgb(var(--ink) / a)
inline ImU32 Ink(float a) { return IM_COL32(255, 255, 255, (int)(a * 255.0f + 0.5f)); }

// The site's named opacity steps.
namespace ink {
inline constexpr float kFull = 1.0f;
inline constexpr float kStrong = 0.93f;   // progress fill
inline constexpr float kBody = 0.733f;    // controls
inline constexpr float kSecondary = 0.564f;
inline constexpr float kMuted = 0.42f;
inline constexpr float kFaint = 0.302f;
inline constexpr float kGhost = 0.251f;
inline constexpr float kBorder = 0.11f;
inline constexpr float kHairline = 0.071f;
inline constexpr float kRule = 0.051f;
inline constexpr float kTrack = 0.094f;   // progress track
inline constexpr float kHover = 0.045f;   // row and nav hover
inline constexpr float kActive = 0.07f;   // selected nav item
} // namespace ink

} // namespace theme
