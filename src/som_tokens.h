// Generated from design/tokens.json by design/build.mjs. Do not edit: change the tokens and rerun.
#pragma once
#include "imgui.h"

namespace som::tokens {

// Colors as ImU32 (IM_COL32: red, green, blue, alpha).
namespace color {
// The canvas behind everything: content, sidebar, phone screens, the login gate.
inline constexpr ImU32 kBg = IM_COL32(7, 7, 8, 255);
// Raised regions: the now-playing panel, the transport bar, the phone mini player, drawers.
inline constexpr ImU32 kSurface1 = IM_COL32(15, 15, 17, 255);
// Resting chips, the search field, menus, artwork placeholders.
inline constexpr ImU32 kSurface2 = IM_COL32(22, 22, 24, 255);
// The selected sidebar item, a pressed chip, the hovered menu item.
inline constexpr ImU32 kSurface3 = IM_COL32(31, 31, 34, 255);
// The selected chip, and nothing else.
inline constexpr ImU32 kSurface4 = IM_COL32(60, 60, 63, 255);
// Hairlines that separate regions: sidebar edge, panel border, the transport's top rule, dividers.
inline constexpr ImU32 kLineSubtle = IM_COL32(255, 255, 255, 18);
// Outlines that frame a control: the search field, Play all, the avatar ring, text fields.
inline constexpr ImU32 kLine = IM_COL32(255, 255, 255, 36);
// The unfilled part of progress and volume tracks.
inline constexpr ImU32 kTrack = IM_COL32(255, 255, 255, 51);
// Titles, the selected nav item, transport glyphs, progress fill, the play disc. On bg and every surface.
inline constexpr ImU32 kInk = IM_COL32(255, 255, 255, 255);
// Artist names, meta lines, resting nav and chip labels, time codes. On bg and surface-1 to surface-4 (6:1 or better).
inline constexpr ImU32 kInkSecondary = IM_COL32(255, 255, 255, 179);
// Footnotes, the version line, column headings, disabled controls. On bg, surface-1, surface-2 and surface-3 (4.8:1 or better).
inline constexpr ImU32 kInkTertiary = IM_COL32(255, 255, 255, 128);
// Glyphs and labels on an ink fill: the play disc's play and pause, the selected full-player tab.
inline constexpr ImU32 kInkOn = IM_COL32(7, 7, 8, 255);
// Hover wash on rows, nav items and icon buttons.
inline constexpr ImU32 kFillHover = IM_COL32(255, 255, 255, 13);
// Pressed wash, and the hover of an item that is already selected.
inline constexpr ImU32 kFillPress = IM_COL32(255, 255, 255, 23);
// Darkens artwork under a hover glyph, and the full player's blurred backdrop.
inline constexpr ImU32 kScrim = IM_COL32(0, 0, 0, 166);
// som violet. Atmosphere only: the aurora and the Recently Played card. Never text, never a control fill.
inline constexpr ImU32 kViolet = IM_COL32(155, 93, 229, 255);
// The aurora's crest, where the ribbon catches light.
inline constexpr ImU32 kVioletBright = IM_COL32(183, 124, 247, 255);
// The aurora's body as it folds away from the crest.
inline constexpr ImU32 kVioletDeep = IM_COL32(61, 42, 99, 255);
// The faint tint the aurora leaves on the canvas and in the transport bar's corner.
inline constexpr ImU32 kVioletHaze = IM_COL32(21, 17, 29, 255);
// Error text: sign-in failures, loads that failed. On bg and surface-1 (7.9:1).
inline constexpr ImU32 kDanger = IM_COL32(255, 122, 110, 255);
// The Windows close button's hover, a platform convention. Windows only.
inline constexpr ImU32 kWinClose = IM_COL32(196, 43, 28, 255);
// Accent choice: red. Like every accent, chosen in Settings in place of ink for the current song, likes, controls and highlights. Ink glyphs sit on it.
inline constexpr ImU32 kAccentRed = IM_COL32(250, 45, 72, 255);
// Accent choice: orange. ink-on glyphs sit on it.
inline constexpr ImU32 kAccentOrange = IM_COL32(255, 149, 0, 255);
// Accent choice: yellow. ink-on glyphs sit on it.
inline constexpr ImU32 kAccentYellow = IM_COL32(255, 214, 10, 255);
// Accent choice: green. ink-on glyphs sit on it.
inline constexpr ImU32 kAccentGreen = IM_COL32(48, 209, 88, 255);
// Accent choice: blue. Ink glyphs sit on it.
inline constexpr ImU32 kAccentBlue = IM_COL32(10, 132, 255, 255);
// Accent choice: purple. Ink glyphs sit on it.
inline constexpr ImU32 kAccentPurple = IM_COL32(191, 90, 242, 255);
// Accent choice: pink. Ink glyphs sit on it.
inline constexpr ImU32 kAccentPink = IM_COL32(255, 55, 150, 255);
} // namespace color

// Lengths in logical pixels at 100% scaling: multiply by the DPI scale before drawing.
namespace space {
// Between a title and its meta line.
inline constexpr float k1 = 4.0f;
// Between an icon and its label inside a button; between chips.
inline constexpr float k2 = 8.0f;
// Between artwork and text in a row; between stacked cards.
inline constexpr float k3 = 12.0f;
// Inside chips and fields (horizontal); between list rows' columns.
inline constexpr float k4 = 16.0f;
// Phone screen margins; padding inside library cards.
inline constexpr float k5 = 20.0f;
// Padding inside the now-playing panel; gap between the content and the panel.
inline constexpr float k6 = 24.0f;
// Desktop sidebar inset; gap between a section heading and the next section.
inline constexpr float k8 = 32.0f;
// Desktop content gutter.
inline constexpr float k10 = 40.0f;
// Between page sections on desktop.
inline constexpr float k12 = 48.0f;
// Empty-state breathing room.
inline constexpr float k16 = 64.0f;
} // namespace space

namespace radius {
// The explicit badge, 40px artwork in queue rows.
inline constexpr float kXs = 4.0f;
// Artwork in song rows, the transport and the mini player.
inline constexpr float kSm = 6.0f;
// Nav items, hovered rows, menu items, album artwork in grids.
inline constexpr float kMd = 10.0f;
// Library cards, the now-playing artwork, the top search result.
inline constexpr float kLg = 14.0f;
// The now-playing panel, drawers and sheets.
inline constexpr float kXl = 18.0f;
// Chips, the search field, outline buttons, the avatar and every play disc.
inline constexpr float kFull = 999.0f;
} // namespace radius

namespace size {
// Icons inside chips, menus and queue rows.
inline constexpr float kIconSm = 16.0f;
// Nav icons, transport side controls, the search glyph.
inline constexpr float kIcon = 20.0f;
// Previous and next in the transport; phone tab bar icons.
inline constexpr float kIconLg = 24.0f;
// Up next and queue rows.
inline constexpr float kArtXs = 40.0f;
// The transport bar and the phone mini player.
inline constexpr float kArtSm = 56.0f;
// Song rows in For you.
inline constexpr float kArtMd = 60.0f;
// The now-playing panel's cover (it shrinks to the panel's width).
inline constexpr float kArtLg = 232.0f;
// Icon buttons: kebab menus, window controls' height, drawer close.
inline constexpr float kControlSm = 32.0f;
// Chips, outline buttons, the avatar, the panel's play disc.
inline constexpr float kControl = 40.0f;
// The transport's play disc.
inline constexpr float kControlLg = 48.0f;
// The smallest hit area on phone; desktop hit areas never shrink below 32px.
inline constexpr float kTouch = 44.0f;
// Search field and text field height.
inline constexpr float kField = 44.0f;
// Sidebar nav item height.
inline constexpr float kNav = 44.0f;
// A For you row: 60px artwork plus 8px above and below.
inline constexpr float kRow = 76.0f;
} // namespace size

namespace layout {
// Desktop sidebar width.
inline constexpr float kSidebar = 216.0f;
// Desktop now-playing panel width.
inline constexpr float kPanel = 296.0f;
// Below this window width the now-playing panel folds away and the transport carries the progress line.
inline constexpr float kPanelMinWindow = 1180.0f;
// Content width from which For you splits into two columns.
inline constexpr float kTwoColumns = 700.0f;
// Desktop top bar: search field and avatar.
inline constexpr float kTopbar = 76.0f;
// Desktop transport bar height.
inline constexpr float kTransport = 88.0f;
// Desktop content inset from the sidebar edge.
inline constexpr float kGutter = 40.0f;
// Phone screen side margins.
inline constexpr float kPhoneMargin = 20.0f;
// Phone mini player height, its progress line along the bottom edge.
inline constexpr float kPhoneMiniPlayer = 68.0f;
// Phone tab bar height above the home indicator inset.
inline constexpr float kPhoneTabBar = 56.0f;
} // namespace layout

namespace shadow {
struct Shadow { float x, y, blur; ImU32 color; };
// Menus and popovers over content.
inline constexpr Shadow kPopover{0.0f, 12.0f, 32.0f, IM_COL32(0, 0, 0, 153)};
// Large artwork that floats: the full player's cover, a lifted album card.
inline constexpr Shadow kArt{0.0f, 18.0f, 48.0f, IM_COL32(0, 0, 0, 179)};
} // namespace shadow

// Durations in seconds.
namespace duration {
// Hover washes, icon brightening.
inline constexpr float kFast = 0.12f;
// Press feedback, chip and nav selection, card lift.
inline constexpr float kBase = 0.2f;
// Drawers, the panel folding away, the full player fading in.
inline constexpr float kSlow = 0.32f;
// Artwork and backdrop crossfades between songs.
inline constexpr float kCrossfade = 0.6f;
// One full drift of the aurora while music plays; it holds still when paused or when motion is reduced.
inline constexpr float kAurora = 48.0f;
} // namespace duration

// Cubic-bezier control points.
namespace easing {
struct Bezier { float x1, y1, x2, y2; };
// Everything that settles: hover, selection, drawers.
inline constexpr Bezier kStandard{0.2f, 0.0f, 0.0f, 1.0f};
// Things leaving the screen: a closing drawer, a dismissed toast.
inline constexpr Bezier kExit{0.4f, 0.0f, 1.0f, 1.0f};
} // namespace easing

// Text styles: size and line height in logical pixels, tracking in em (multiply by size).
namespace type {
struct Style { float size, lineHeight; int weight; float tracking; const char* file; };
// The wordmark at the top of the sidebar and the phone header, with a small TM.
inline constexpr Style kWordmark{40.0f, 40.0f, 600, -0.04f, "Inter-SemiBold.ttf"};
// Page titles on album, artist and collection pages.
inline constexpr Style kHero{40.0f, 44.0f, 600, -0.025f, "Inter-SemiBold.ttf"};
// Section headings: For you, Your library, Top albums.
inline constexpr Style kDisplay{26.0f, 32.0f, 600, -0.02f, "Inter-SemiBold.ttf"};
// The song in the now-playing panel; drawer headings; empty-state titles.
inline constexpr Style kTitle{20.0f, 26.0f, 600, -0.01f, "Inter-SemiBold.ttf"};
// Synced lyrics in the full player, drawn from 24 to 40px with the window.
inline constexpr Style kLyric{40.0f, 48.0f, 600, -0.02f, "Inter-SemiBold.ttf"};
// Library card titles, the top search result.
inline constexpr Style kHeadline{15.0f, 20.0f, 600, 0.0f, "Inter-SemiBold.ttf"};
// Song titles in lists and in the transport bar.
inline constexpr Style kBodyStrong{15.0f, 20.0f, 500, 0.0f, "Inter-Medium.ttf"};
// Field text and hints, menu items, running copy.
inline constexpr Style kBody{14.0f, 20.0f, 400, 0.0f, "Inter-Regular.ttf"};
// Nav items, chips and button labels.
inline constexpr Style kLabel{14.0f, 20.0f, 500, 0.0f, "Inter-Medium.ttf"};
// The line under a title: artist, album, year, duration, joined by a bullet.
inline constexpr Style kMeta{13.0f, 18.0f, 400, 0.0f, "Inter-Regular.ttf"};
// Small labels over lists, column headings, queue rows' artists.
inline constexpr Style kCaption{12.0f, 16.0f, 500, 0.0f, "Inter-Medium.ttf"};
// Time codes under a progress bar, the footer link and version line.
inline constexpr Style kMicro{11.0f, 14.0f, 400, 0.0f, "Inter-Regular.ttf"};
} // namespace type

} // namespace som::tokens
