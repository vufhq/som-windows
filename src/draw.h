#pragma once
#include <string>
#include "imgui.h"

// Vector drawing for som: icons, the mark, the orbital cover art and type details, all drawn with
// ImDrawList so they stay sharp at any DPI. Shapes follow the website's SVGs and CSS.
namespace som::draw {

enum class Icon {
  Play, Pause, Previous, Next, Shuffle, Repeat, RepeatOne, Heart, HeartFilled, Volume, VolumeMuted,
  Home, HomeFilled, Discover, DiscoverFilled, Library, LibraryFilled, Artists, ArtistsFilled, Search,
  Asterisk, ArrowUpRight, ChevronLeft, ChevronRight, ChevronDown, Queue, Lyrics, Ellipsis, EllipsisVertical,
  Expand, Contract, Settings, LogOut, History, Disc, Sliders,
  WinMinimize, WinMaximize, WinRestore, WinClose,
};

void DrawIcon(ImDrawList* dl, Icon icon, ImVec2 center, float size, ImU32 col);

// One ribbon of the aurora: a soft band of violet light along a cubic curve whose control points
// are given in 0..1 of `min`..`max`. `width` is the band's half-width in 0..1 of the box height.
struct Ribbon {
  ImVec2 p0, p1, p2, p3;
  float width;
  float strength; // 0..1, how much light it carries
};
void DrawRibbon(ImDrawList* dl, ImVec2 min, ImVec2 max, const Ribbon& ribbon, float alpha);

// The aurora from the reference artwork: violet smoke drifting across the top of the window.
// `phase` (0..1, wrapping) drifts it; hold it still to keep the frame static.
void Aurora(ImDrawList* dl, ImVec2 min, ImVec2 max, float phase, float alpha);

// A single wisp, for corners and the Recently Played card.
void Wisp(ImDrawList* dl, ImVec2 min, ImVec2 max, float phase, float alpha, bool rising);

// The som mark (a fluid "s" with a detached drop), centred, `height` tall.
void Logo(ImDrawList* dl, ImVec2 center, float height, ImU32 col);

struct CoverText {
  ImFont* caption;
  ImFont* title;
  const char* artist;
  const char* trackTitle;
  int number;
};

// Original geometric album art: silver orbits on black, tinted per track as on the website.
// `time` < 0 holds the orbits still; otherwise they float. `text` adds the printed details.
void Cover(ImDrawList* dl, ImVec2 min, float size, int index, float rounding, float time, const CoverText* text = nullptr);

// Animated level bars, left edge at `left`, vertically centred on left.y.
void Waveform(ImDrawList* dl, ImVec2 left, float height, float barWidth, float gap, int bars, float time, bool playing, ImU32 col);

float TextWidth(ImFont* font, float size, const char* text);
float TrackedWidth(ImFont* font, float size, const char* text, float tracking);
void TextTracked(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* text, float tracking);
void TextEllipsis(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* text, float maxWidth);

ImU32 WithAlpha(ImU32 col, float alpha);
ImU32 Mix(ImU32 a, ImU32 b, float t);

// "1,248"
std::string Thousands(long long n);

} // namespace som::draw
