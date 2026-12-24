#pragma once
#include <algorithm>
#include <string_view>
#include "imgui.h"

// som's look, from the Mac's Theme.swift, Appearance.swift and Platform.swift: the "Static Dusk" palette's
// blue-black grounds and one ink (white) at measured opacities. Sizes are in points, a pixel each at 96 DPI.
namespace som::look {

constexpr ImU32 Hex(unsigned rgb, float alpha = 1) {
  return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, (unsigned)(alpha * 255 + 0.5f));
}
constexpr ImU32 Ink(float alpha) { return Hex(0xFFFFFF, alpha); }
constexpr ImU32 Black(float alpha) { return Hex(0x000000, alpha); }
// The colour with its opacity multiplied.
constexpr ImU32 Faded(ImU32 color, float by) {
  return (color & ~IM_COL32_A_MASK) | ((ImU32)((float)(color >> IM_COL32_A_SHIFT) * std::clamp(by, 0.0f, 1.0f) + 0.5f) << IM_COL32_A_SHIFT);
}
constexpr ImU32 Mix(ImU32 a, ImU32 b, float t) {
  ImU32 out = 0;
  for (int shift = 0; shift < 32; shift += 8) {
    const float from = (float)((a >> shift) & 0xFF), to = (float)((b >> shift) & 0xFF);
    out |= (ImU32)(from + (to - from) * std::clamp(t, 0.0f, 1.0f) + 0.5f) << shift;
  }
  return out;
}

inline constexpr ImU32 kBg = Hex(0x0C0C10);
inline constexpr ImU32 kSurface = Hex(0x1E1F2A);  // sheets, bars, the search field, monograms
inline constexpr ImU32 kSurface2 = Hex(0x3A3B50); // menus and notices
inline constexpr ImU32 kSidebar = Hex(0x060608);
inline constexpr ImU32 kOnInk = Hex(0x0C0C10);    // text on white
inline constexpr ImU32 kGlowDeep = Hex(0x5B5D7E), kGlowSoft = Hex(0x6B6D95);
inline constexpr ImU32 kCard = Hex(0x1E1F2A);
inline constexpr ImU32 kChip = Ink(0.07f), kChipSelected = Ink(0.2f);

namespace ink {
inline constexpr float kFull = 1, kStrong = 0.93f, kBody = 0.733f, kSecondary = 0.564f, kMuted = 0.42f, kFaint = 0.302f, kGhost = 0.251f, kBorder = 0.11f,
                       kHairline = 0.071f, kRule = 0.051f, kTrack = 0.094f, kHover = 0.045f, kActive = 0.07f;
}
namespace radius {
inline constexpr float kThumb = 6, kArt = 8, kCover = 10, kControl = 12, kCard = 16, kPanel = 18;
}
namespace spacing {
inline constexpr float kSection = 28, kHeading = 12, kShelf = 16, kTile = 12, kInset = 12;
}
namespace full_player {
inline constexpr ImU32 kScrim = Hex(0x0C0C10, 0.55f), kButtonFill = Ink(0.18f);
}
namespace layout {
inline constexpr float kHit = 32, kPagePadding = 32, kPageTitle = 30, kSectionTitle = 17, kShelfCard = 190, kChipHeight = 32, kCompactChipHeight = 28,
                       kQuickPickArt = 48, kLibraryCardHeight = 148, kLibraryCardsMaxWidth = 780, kCardTitle = 15, kGenreCard = 180, kLogotype = 34,
                       kCompactLogotype = 22, kHomeSection = 22, kPlaylistCover = 200;
inline constexpr int kQuickPickRows = 4;
// Two and a half columns across a typical window, never wider than a comfortable row.
constexpr float QuickPickColumn(float width) { return std::min(400.0f, std::max(280.0f, (width - kPagePadding * 2) / 2.5f)); }
}

struct Accent {
  const char* id;
  const char* title;
  unsigned rgb;
  bool darkText; // what is legible on it
  constexpr ImU32 Color(float alpha = 1) const { return Hex(rgb, alpha); }
  constexpr ImU32 On() const { return darkText ? kOnInk : Hex(0xFFFFFF); }
};
inline constexpr Accent kAccents[] = {
    {"white", "White", 0xFFFFFF, true}, {"red", "Red", 0xFA2D48, false},    {"orange", "Orange", 0xFF9500, true},   {"yellow", "Yellow", 0xFFD60A, true},
    {"green", "Green", 0x30D158, true}, {"blue", "Blue", 0x0A84FF, false}, {"purple", "Purple", 0xBF5AF2, false}, {"pink", "Pink", 0xFF3796, false},
};
constexpr const Accent& AccentNamed(std::string_view id) {
  for (const Accent& a : kAccents)
    if (id == a.id) return a;
  return kAccents[0];
}

} // namespace som::look
