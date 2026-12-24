// The som interface, laid out from the design reference: the sidebar (wordmark, navigation,
// settings), the top bar (search, account), the content (chips, sections, song lists and library
// cards), the now-playing panel with Up next, and the transport bar. Every colour, size, radius and
// text style comes from the design tokens (som_tokens.h, generated from design/tokens.json and
// shared with som for Mac and the phone app). Immediate mode throughout; every surface is drawn
// with ImDrawList over invisible hit areas.
#define IMGUI_DEFINE_MATH_OPERATORS
#include "app.h"

#include <shellapi.h>
#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "imgui.h"

#include "app_model.h"
#include "artwork.h"
#include "catalog.h"
#include "draw.h"
#include "json.h"
#include "legacy_ui.h"
#include "legacy_net.h"
#include "net.h"
#include "theme.h"
#include "update.h"
#include "util.h"

namespace som {
namespace {

using draw::Icon;
using theme::Accent;
using theme::Ink;
using theme::OnAccent;
namespace ink = theme::ink;
namespace tk = som::tokens;
namespace col = som::tokens::color;

constexpr float kPi = 3.14159265f;

enum class View { Home, Discover, Search, Album, Artist, Artists, Library, Liked, Recent };

struct Route {
  View view = View::Home;
  int64_t id = 0;
  bool operator==(const Route&) const = default;
};

// Where the regions of the window sit this frame, in physical pixels.
struct Frame {
  float W = 0, H = 0;
  float side = 0, top = 0, bar = 0;
  bool panel = false; // the now-playing panel fits beside the content
  ImVec2 panelMin, panelMax;
};

struct State {
  HWND hwnd = nullptr;
  std::unique_ptr<AppModel> app;
  Chrome chrome;
  Route route;
  std::vector<Route> back, forward;
  bool scrollTop = false, scrollToAlbums = false;
  char query[128] = "";
  double queryEditedAt = -1;
  bool searchActive = false, focusSearch = false;
  int64_t selected = 0;
  bool topExpanded = false, searchExpanded = false, queueOpen = false;
  bool lyricsOpen = false;
  int64_t lyricsSongId = 0;
  bool lyricsFollow = true;
  double lyricsLastTime = 0;
  bool openMenu = false, openAlbumMenu = false, openAccount = false, openSettings = false, openClearRecent = false;
  ImVec2 accountAnchor;
  Song menuSong;
  Album menuAlbum;
  bool loggedIn = false;
  char loginUser[128] = "";
  char loginPass[128] = "";
  bool loginBusy = false;   // a sign-in request is in flight
  std::string loginError;   // inline message under the fields
  bool loginFocusUser = true;
  bool loginActiveUser = false, loginActivePass = false;
  // The full player: the window given over to the cover, the controls and big lyrics.
  bool fullOpen = false, fullQueue = false, fullscreen = false;
  WINDOWPLACEMENT placement{sizeof(WINDOWPLACEMENT)}; // restored when leaving full screen
  int64_t fullSongId = 0;
  float fullScroll = 0, fullQueueScroll = 0;
  double fullManualAt = -100; // last manual scroll; following resumes a few seconds later
  double fullLastTime = 0;
  bool fullSeeking = false;
  float fullSeekFraction = 0;
  std::string backdrop, backdropOld;
  double backdropAt = -100;
  float dpi = 1.0f;
  float auroraPhase = 0.2f; // drifts only while music plays
  bool animating = false, seeking = false;
  float seekFraction = 0;
  int errorSeen = 0;
  double errorShownAt = -100;
  std::unordered_map<ImGuiID, float> anims;
};
State g;

inline float S(float v) { return v * g.dpi; }
inline float Fs(ImFont* f) { return f->FontSize; }
float Time() { return (float)ImGui::GetTime(); }

// Eases toward `target`, frame-rate independent. Keeps the loop drawing until it settles.
float Anim(ImGuiID id, float target, float speed = 18.0f) {
  auto [it, fresh] = g.anims.try_emplace(id, target);
  float& v = it->second;
  if (!fresh) {
    v += (target - v) * (1.0f - std::exp(-speed * ImGui::GetIO().DeltaTime));
    if (std::fabs(target - v) < 0.004f) v = target;
    else g.animating = true;
  }
  return v;
}

struct Hit {
  bool pressed = false, hovered = false, held = false, doubleClicked = false, rightClicked = false;
  float hover = 0;
};

Hit HitArea(const char* id, ImVec2 pos, ImVec2 size, bool allowOverlap = false) {
  ImGui::SetCursorScreenPos(pos);
  if (allowOverlap) ImGui::SetNextItemAllowOverlap();
  Hit h;
  h.pressed = ImGui::InvisibleButton(id, ImVec2(std::max(size.x, 1.0f), std::max(size.y, 1.0f)));
  h.hovered = ImGui::IsItemHovered();
  h.held = ImGui::IsItemActive();
  h.doubleClicked = h.hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
  h.rightClicked = h.hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right);
  h.hover = Anim(ImGui::GetItemID(), h.hovered ? 1.0f : 0.0f);
  return h;
}

// A hover amount for a region that holds other controls (a row with a menu button in it).
float RegionHover(const char* id, ImVec2 a, ImVec2 b) {
  const bool inside = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(a, b);
  return Anim(ImGui::GetID(id), inside ? 1.0f : 0.0f);
}

bool Motion() {
  BOOL motion = TRUE;
  SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &motion, 0);
  return motion != FALSE;
}

// --- Formatting --------------------------------------------------------------------------------

constexpr const char* kDot = " \xE2\x80\xA2 "; // " • ", the meta separator

std::string Clock(double seconds) {
  const int s = std::max(0, (int)seconds);
  char buf[16];
  snprintf(buf, sizeof buf, "%d:%02d", s / 60, s % 60);
  return buf;
}

std::string Year(const std::string& iso) { return iso.size() >= 4 ? iso.substr(0, 4) : iso; }

std::string LongDate(const std::string& iso) {
  static const char* kMonths[] = {"January", "February", "March", "April", "May", "June",
                                  "July", "August", "September", "October", "November", "December"};
  if (iso.size() < 10) return Year(iso);
  const int y = atoi(iso.substr(0, 4).c_str()), m = atoi(iso.substr(5, 2).c_str()), d = atoi(iso.substr(8, 2).c_str());
  if (m < 1 || m > 12) return Year(iso);
  char buf[48];
  snprintf(buf, sizeof buf, "%s %d, %d", kMonths[m - 1], d, y);
  return buf;
}

// iTunes names singles "Title - Single" and EPs "Title - EP".
std::string AlbumTitle(const std::string& title, const char** kind = nullptr) {
  for (const char* suffix : {" - Single", " - EP"}) {
    const size_t n = strlen(suffix);
    if (title.size() > n && title.compare(title.size() - n, n, suffix) == 0) {
      if (kind) *kind = suffix[3] == 'S' ? "Single" : "EP";
      return title.substr(0, title.size() - n);
    }
  }
  if (kind) *kind = "Album";
  return title;
}

// "ken carson • 2:47"
std::string SongMeta(const Song& s) {
  std::string meta = s.artist;
  if (s.durationMs > 0) meta += kDot + Clock(s.durationMs / 1000.0);
  return meta;
}

// "1,248 songs"
std::string Count(size_t n, const char* one, const char* many) {
  return draw::Thousands((long long)n) + " " + (n == 1 ? one : many);
}

// --- Actions -----------------------------------------------------------------------------------

bool IsCurrent(int64_t id) {
  const Song* s = g.app->player.Current();
  return s && s->id == id;
}
bool Playing() { return g.app->player.ShowPlaying(); }

void PlayFrom(const std::vector<Song>& songs, int i) {
  if (IsCurrent(songs[i].id) && g.app->player.Loaded()) g.app->player.Toggle();
  else g.app->player.Play(songs, i);
}

void PlayAlbum(int64_t id) { g.app->PlayAlbum(id); }

void Go(Route r) {
  if (r == g.route) return;
  g.back.push_back(g.route);
  g.forward.clear();
  g.route = r;
  g.scrollTop = true;
  g.queueOpen = false;
}

void Back() {
  if (g.back.empty()) return;
  g.forward.push_back(g.route);
  g.route = g.back.back();
  g.back.pop_back();
  g.scrollTop = true;
}

void Forward() {
  if (g.forward.empty()) return;
  g.back.push_back(g.route);
  g.route = g.forward.back();
  g.forward.pop_back();
  g.scrollTop = true;
}

// The top-level destination a view belongs to: what the sidebar and the chips light up.
View Section(View v) {
  switch (v) {
    case View::Liked: case View::Recent: return View::Library;
    default: return v;
  }
}

bool TopLevel(View v) { return v == View::Home || v == View::Discover || v == View::Artists || v == View::Library; }

void OpenUrl(const std::string& url) {
  if (url.rfind("https://", 0) == 0) ShellExecuteW(nullptr, L"open", Widen(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void OpenSongMenu(const Song& song) {
  g.menuSong = song;
  g.openMenu = true;
}

void OpenAlbumMenu(const Album& album) {
  g.menuAlbum = album;
  g.openAlbumMenu = true;
}

// The lyrics and queue drawers share the right-hand side: opening one closes the other.
void ToggleLyrics() {
  g.lyricsOpen = !g.lyricsOpen;
  if (!g.lyricsOpen) return;
  g.queueOpen = false;
  g.lyricsFollow = true;
  g.lyricsLastTime = -100;
}

void ToggleQueue() {
  g.queueOpen = !g.queueOpen;
  if (g.queueOpen) g.lyricsOpen = false;
}

// Full screen: a borderless window over the whole monitor (and the taskbar), restored afterwards.
void SetFullscreen(bool on) {
  if (on == g.fullscreen || !g.hwnd) return;
  if (on) {
    MONITORINFO mi{sizeof mi};
    if (!GetWindowPlacement(g.hwnd, &g.placement) || !GetMonitorInfoW(MonitorFromWindow(g.hwnd, MONITOR_DEFAULTTONEAREST), &mi)) return;
    g.fullscreen = true; // before SetWindowPos, whose WM_NCCALCSIZE must skip the maximized inset
    SetWindowLongPtrW(g.hwnd, GWL_STYLE, (GetWindowLongPtrW(g.hwnd, GWL_STYLE) & ~WS_OVERLAPPEDWINDOW) | WS_POPUP);
    const RECT& r = mi.rcMonitor;
    SetWindowPos(g.hwnd, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
  } else {
    g.fullscreen = false;
    SetWindowLongPtrW(g.hwnd, GWL_STYLE, (GetWindowLongPtrW(g.hwnd, GWL_STYLE) & ~WS_POPUP) | WS_OVERLAPPEDWINDOW);
    SetWindowPlacement(g.hwnd, &g.placement);
    SetWindowPos(g.hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
  }
}

void OpenFull(bool fullscreen) {
  if (!g.app->player.Current()) return;
  if (!g.fullOpen) {
    g.fullOpen = true;
    g.fullSongId = 0; // land on the current line without scrolling to it
    g.fullManualAt = -100;
  }
  if (fullscreen) SetFullscreen(true);
}

void CloseFull() {
  g.fullOpen = false;
  g.fullSeeking = false;
  SetFullscreen(false);
}

// Back to the sign-in gate. Playback stops; the email stays to prefill the form.
void LogOut() {
  if (g.app->player.ShowPlaying()) g.app->player.Pause();
  CloseFull();
  g.queueOpen = g.lyricsOpen = false;
  g.route = {};
  g.back.clear();
  g.forward.clear();
  g.loginError.clear();
  memset(g.loginPass, 0, sizeof g.loginPass);
  g.loginFocusUser = true;
  g.loggedIn = false;
}

const char* QueueMode() {
  return g.app->player.Repeat() == Player::RepeatMode::One ? "Repeating this song" : g.app->player.Shuffle() ? "Shuffled"
       : g.app->player.Repeat() == Player::RepeatMode::All ? "Repeating the queue" : "Playing in order";
}

// --- Controls ----------------------------------------------------------------------------------

// A text style with its tracking (som_tokens.h `type`), ellipsized when it can't fit.
void Heading(ImDrawList* dl, ImFont* font, const tk::type::Style& style, ImVec2 pos, ImU32 color, const char* text, float maxWidth = FLT_MAX) {
  const float size = Fs(font), tracking = size * style.tracking;
  if (draw::TrackedWidth(font, size, text, tracking) <= maxWidth) draw::TextTracked(dl, font, size, pos, color, text, tracking);
  else draw::TextEllipsis(dl, font, size, pos, color, text, maxWidth);
}

// The heart beside a song: filled in the accent once liked.
bool LikeButton(ImDrawList* dl, const char* id, bool liked, ImVec2 center, float box, float iconSize) {
  const Hit h = HitArea(id, center - ImVec2(box, box) * 0.5f, ImVec2(box, box));
  const float scale = h.held ? 0.92f : 1.0f + 0.07f * h.hover;
  draw::DrawIcon(dl, liked ? Icon::HeartFilled : Icon::Heart, center, iconSize * scale, liked ? Accent() : Ink(ink::kSecondary + (1 - ink::kSecondary) * h.hover));
  return h.pressed;
}

bool IconButton(ImDrawList* dl, const char* id, Icon icon, ImVec2 center, float box, float iconSize, float alpha, bool on = false, bool enabled = true) {
  const Hit h = HitArea(id, center - ImVec2(box, box) * 0.5f, ImVec2(box, box));
  const float a = !enabled ? ink::kDisabled : on ? 1.0f : alpha + (1.0f - alpha) * h.hover;
  const float scale = !enabled ? 1.0f : h.held ? 0.92f : 1.0f + 0.07f * h.hover;
  draw::DrawIcon(dl, icon, center, iconSize * scale, on && enabled ? Accent() : Ink(a));
  if (on) dl->AddCircleFilled(center + ImVec2(0, iconSize * 0.8f), S(1.6f), Accent(0.9f));
  return enabled && h.pressed;
}

enum class PillKind { Primary, Outline };

float PillHeight() { return S(38); }
float PillWidth(ImFont* font, const char* label, bool icon) {
  return S(36) + draw::TextWidth(font, Fs(font), label) + (icon ? S(24) : 0);
}

// Round buttons in the accent: Primary is a solid fill ("Play"); Outline is a hairline ring
// ("Play all", "Shuffle", "Try again").
bool Pill(ImDrawList* dl, const char* id, ImFont* font, ImVec2 pos, const char* label, PillKind kind, bool withIcon = false, Icon icon = Icon::Play) {
  const ImVec2 size{PillWidth(font, label, withIcon), PillHeight()};
  const Hit h = HitArea(id, pos, size);
  const ImVec2 max = pos + size;
  const float r = size.y / 2;
  ImU32 fg;
  if (kind == PillKind::Primary) {
    dl->AddRectFilled(pos, max, Accent(1.0f - 0.12f * h.hover), r);
    fg = OnAccent();
  } else {
    if (h.hover > 0.001f) dl->AddRectFilled(pos, max, Accent(ink::kHover * h.hover), r);
    dl->AddRect(pos, max, Accent(ink::kLine + (0.4f - ink::kLine) * h.hover), r, 0, S(1));
    fg = Accent();
  }
  float x = pos.x + S(18);
  if (withIcon) {
    draw::DrawIcon(dl, icon, {x + S(8), pos.y + size.y / 2}, S(16) * (h.held ? 0.94f : 1.0f), fg);
    x += S(24);
  }
  dl->AddText(font, Fs(font), {x, pos.y + (size.y - Fs(font)) / 2}, fg, label);
  return h.pressed;
}

// Text that navigates: it brightens and underlines on hover.
bool LinkText(ImDrawList* dl, const char* id, ImFont* font, float size, ImVec2 pos, const std::string& text, float maxWidth, float alpha) {
  const float w = std::min(draw::TextWidth(font, size, text.c_str()), maxWidth);
  const Hit h = HitArea(id, pos, {w, size + S(2)});
  const ImU32 color = Ink(alpha + (1 - alpha) * h.hover);
  draw::TextEllipsis(dl, font, size, pos, color, text.c_str(), maxWidth);
  if (h.hovered) {
    dl->AddLine({pos.x, pos.y + size + S(1)}, {pos.x + w, pos.y + size + S(1)}, color, S(1));
    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
  }
  return h.pressed;
}

// A track with an accent fill and a round knob, as in the reference's progress and volume. Returns
// true while dragging; `value` is 0..1.
bool Slider(ImDrawList* dl, const char* id, ImVec2 a, float width, float& value, bool& released, float thickness, bool knob = true) {
  const Hit h = HitArea(id, a - ImVec2(S(6), S(10)), ImVec2(width + S(12), S(20)));
  released = ImGui::IsItemDeactivated();
  if (h.held) value = std::clamp((ImGui::GetMousePos().x - a.x) / width, 0.0f, 1.0f);
  const float grow = Anim(ImGui::GetID((std::string(id) + "#grow").c_str()), (h.hovered || h.held) ? 1.0f : 0.0f);
  const float t = thickness;
  dl->AddRectFilled({a.x, a.y - t / 2}, {a.x + width, a.y + t / 2}, col::kTrack, t);
  if (value > 0) dl->AddRectFilled({a.x, a.y - t / 2}, {a.x + std::max(t, width * value), a.y + t / 2}, Accent(), t);
  if (knob || grow > 0.01f) dl->AddCircleFilled({a.x + width * value, a.y}, S(5) + S(1.5f) * grow, Ink(knob ? 1.0f : grow), 24);
  return h.held;
}

// The current song's progress; seeks when released.
float ProgressSlider(ImDrawList* dl, const char* id, ImVec2 a, float width, float thickness, bool knob) {
  const double duration = std::max(1.0, g.app->player.Duration());
  float fraction = g.seeking ? g.seekFraction : (float)std::clamp(g.app->player.DisplayTime() / duration, 0.0, 1.0);
  bool released = false;
  g.seeking = Slider(dl, id, a, width, fraction, released, thickness, knob) && g.app->player.Loaded();
  if (g.seeking) g.seekFraction = fraction;
  if (released && g.app->player.Loaded()) g.app->player.Seek(fraction * duration);
  return fraction;
}

// Artwork, with som's orbital cover as the placeholder while it loads (or when there is none).
void Art(ImDrawList* dl, const std::string& url, int64_t seed, ImVec2 p, float size, float rounding) {
  float fade = 1.0f;
  const ImTextureID tex = artwork::Get(url, size, &fade);
  if (!tex || fade < 1.0f) draw::Cover(dl, p, size, (int)(seed % 4 + 4) % 4, rounding, -1);
  if (tex) dl->AddImageRounded(tex, p, p + ImVec2(size, size), {0, 0}, {1, 1}, IM_COL32(255, 255, 255, (int)(255 * fade)), rounding);
  dl->AddRect(p, p + ImVec2(size, size), Ink(0.06f), rounding);
}

float ExplicitBadge(ImDrawList* dl, const Fonts& f, ImVec2 pos, float size) {
  dl->AddRectFilled(pos, pos + ImVec2(size, size), Ink(0.2f), S(tk::radius::kXs) * 0.6f);
  const float cap = size * 0.74f;
  const float w = draw::TextWidth(f.caption, cap, "E");
  dl->AddText(f.caption, cap, pos + ImVec2((size - w) / 2, (size - cap) / 2 - S(0.5f)), Ink(0.85f), "E");
  return size;
}

// The accent disc (white with a dark glyph by default): every primary play control in som.
bool PlayDisc(ImDrawList* dl, const char* id, ImVec2 c, float diameter, bool playing, bool enabled) {
  const Hit h = HitArea(id, c - ImVec2(diameter, diameter) * 0.5f, {diameter, diameter});
  const float r = diameter / 2 * (!enabled ? 1.0f : h.held ? 0.94f : 1.0f + 0.04f * h.hover);
  dl->AddCircleFilled(c, r, enabled ? Accent() : Ink(0.25f), 48);
  draw::DrawIcon(dl, playing ? Icon::Pause : Icon::Play, c + ImVec2(playing ? 0 : diameter * 0.03f, 0), diameter * 0.42f * r / (diameter / 2), enabled ? OnAccent() : theme::kOnInk);
  if (enabled && g.app->player.Matching()) {
    // Finding the song on the music server.
    const float t = Time() * 5.0f;
    dl->PathArcTo(c, r + S(5), t, t + 1.9f, 32);
    dl->PathStroke(Ink(0.7f), 0, S(2));
    g.animating = true;
  }
  return enabled && h.pressed;
}

void PlayBadge(ImDrawList* dl, ImVec2 c, float amount, bool pause) {
  if (amount <= 0.01f) return;
  dl->AddCircleFilled(c + ImVec2(0, S(2)), S(20), IM_COL32(0, 0, 0, (int)(110 * amount)), 32);
  dl->AddCircleFilled(c, S(19) * (0.85f + 0.15f * amount), Accent(amount), 32);
  draw::DrawIcon(dl, pause ? Icon::Pause : Icon::Play, c + ImVec2(pause ? 0 : S(1), 0), S(15), draw::WithAlpha(OnAccent(), amount));
}

// An on/off switch: on is an accent track.
bool Toggle(ImDrawList* dl, const char* id, ImVec2 pos, bool on) {
  const ImVec2 size{S(40), S(24)};
  const Hit h = HitArea(id, pos, size);
  const float t = Anim(ImGui::GetID((std::string(id) + "#knob").c_str()), on ? 1.0f : 0.0f);
  dl->AddRectFilled(pos, pos + size, draw::Mix(theme::kSurface4, Accent(), t), size.y / 2);
  if (h.hover > 0.01f && !on) dl->AddRect(pos, pos + size, Ink(0.2f * h.hover), size.y / 2, 0, S(1));
  const float r = size.y / 2 - S(3);
  dl->AddCircleFilled({pos.x + size.y / 2 + (size.x - size.y) * t, pos.y + size.y / 2}, r, draw::Mix(Ink(0.85f), OnAccent(), t), 24);
  return h.pressed;
}

// Fades vertices that fall outside a rounded rectangle: ribbons clipped to a card's corners.
void RoundMask(ImDrawList* dl, int firstVertex, ImVec2 a, ImVec2 b, float r) {
  for (int i = firstVertex; i < dl->VtxBuffer.Size; ++i) {
    ImDrawVert& v = dl->VtxBuffer[i];
    const float cx = std::clamp(v.pos.x, a.x + r, b.x - r), cy = std::clamp(v.pos.y, a.y + r, b.y - r);
    const float dx = v.pos.x - cx, dy = v.pos.y - cy;
    const float outside = std::sqrt(dx * dx + dy * dy) - r;
    if (outside > -1.0f) v.col = draw::WithAlpha(v.col, std::clamp(-outside, 0.0f, 1.0f));
  }
}

// A rounded rectangle filled with `color`, transparent at `from` and full at the bottom edge.
void FadeUp(ImDrawList* dl, ImVec2 a, ImVec2 b, float r, ImU32 color, float from) {
  const int first = dl->VtxBuffer.Size;
  dl->AddRectFilled(a, b, color, r);
  for (int i = first; i < dl->VtxBuffer.Size; ++i) {
    ImDrawVert& v = dl->VtxBuffer[i];
    const float t = std::clamp((v.pos.y - from) / std::max(1.0f, b.y - from), 0.0f, 1.0f);
    v.col = draw::WithAlpha(v.col, t * t * (3 - 2 * t));
  }
}

// --- Window controls and top bar ---------------------------------------------------------------

// Minimize, maximize and close at the right of an `h`-tall band; returns their left edge.
float WindowControls(ImDrawList* dl, float W, float h) {
  const float bw = S(46);
  const float cx = W - 3 * bw;
  const bool maximized = IsZoomed(g.hwnd);
  struct Button { const char* id; Icon icon; };
  const Button buttons[] = {{"##min", Icon::WinMinimize}, {"##max", maximized ? Icon::WinRestore : Icon::WinMaximize}, {"##close", Icon::WinClose}};
  for (int i = 0; i < 3; ++i) {
    const ImVec2 p{cx + i * bw, 0};
    const Hit hit = HitArea(buttons[i].id, p, {bw, h});
    if (hit.hover > 0.001f) dl->AddRectFilled(p, p + ImVec2(bw, h), i == 2 ? draw::WithAlpha(col::kWinClose, hit.hover) : Ink(ink::kHover * 1.4f * hit.hover));
    draw::DrawIcon(dl, buttons[i].icon, p + ImVec2(bw / 2, h / 2), std::round(S(10)), Ink(ink::kSecondary + (1 - ink::kSecondary) * hit.hover));
    if (hit.pressed) {
      if (i == 0) ShowWindow(g.hwnd, SW_MINIMIZE);
      else if (i == 1) ShowWindow(g.hwnd, maximized ? SW_RESTORE : SW_MAXIMIZE);
      else PostMessageW(g.hwnd, WM_CLOSE, 0, 0);
    }
  }
  g.chrome.controls = {(LONG)cx, 0, (LONG)W, (LONG)h};
  return cx;
}

RECT ToRect(ImVec2 a, ImVec2 b) { return {(LONG)a.x, (LONG)a.y, (LONG)std::ceil(b.x), (LONG)std::ceil(b.y)}; }

char AccountInitial() {
  for (const char c : g.app->settings.email)
    if (isalnum((unsigned char)c)) return (char)toupper((unsigned char)c);
  return 0;
}

// Search on the left (where the content starts), the account on the right. The band itself drags
// the window.
void TopBar(ImDrawList* dl, const Fonts& f, const Frame& fr) {
  g.chrome.caption = {0, 0, (LONG)fr.W, (LONG)fr.top};
  const float controlsX = WindowControls(dl, fr.W, S(34));

  // Account
  const float r = S(tk::size::kControl) / 2;
  const ImVec2 ac{controlsX - S(14) - r, fr.top / 2 + S(2)};
  const Hit account = HitArea("##account", ac - ImVec2(r, r), {2 * r, 2 * r});
  dl->AddCircleFilled(ac, r, draw::Mix(theme::kSurface3, theme::kSurface4, account.hover * 0.6f), 40);
  dl->AddCircle(ac, r, Ink(ink::kLine + 0.2f * account.hover), 40, S(1));
  if (const char initial = AccountInitial()) {
    const char text[2] = {initial, 0};
    const float w = draw::TextWidth(f.label, Fs(f.label), text);
    dl->AddText(f.label, Fs(f.label), ac - ImVec2(w / 2, Fs(f.label) / 2), Ink(1), text);
  } else {
    draw::Logo(dl, ac, S(16), Ink(1));
  }
  if (account.pressed) { g.openAccount = true; g.accountAnchor = {ac.x + r, ac.y + r + S(8)}; }
  if (account.hovered && !g.app->settings.email.empty()) ImGui::SetTooltip("%s", g.app->settings.email.c_str());
  g.chrome.holes[1] = ToRect(ac - ImVec2(r, r), ac + ImVec2(r, r));

  // Search
  const float fieldH = S(tk::size::kField);
  const float x = fr.side + S(tk::layout::kGutter);
  const float w = std::max(S(180), std::min(S(560), ac.x - r - S(32) - x));
  const ImVec2 sMin{x, std::floor((fr.top - fieldH) / 2) + S(2)}, sMax{x + w, sMin.y + fieldH};
  const float focus = Anim(ImGui::GetID("##searchfocus"), g.searchActive ? 1.0f : 0.0f);
  const float hover = RegionHover("##searchhover", sMin, sMax);
  dl->AddRectFilled(sMin, sMax, draw::WithAlpha(theme::kSurface2, 0.82f + 0.18f * std::max(focus, hover)), fieldH / 2);
  dl->AddRect(sMin, sMax, Ink(ink::kLine + 0.08f * hover + 0.25f * focus), fieldH / 2, 0, S(1));
  draw::DrawIcon(dl, Icon::Search, {x + S(24), sMin.y + fieldH / 2}, S(18), Ink(ink::kSecondary + (1 - ink::kSecondary) * focus));
  ImGui::SetCursorScreenPos({x + S(44), sMin.y + (fieldH - (Fs(f.body) + S(12))) / 2});
  ImGui::SetNextItemWidth(w - S(62));
  if (g.focusSearch) { ImGui::SetKeyboardFocusHere(); g.focusSearch = false; }
  if (ImGui::InputTextWithHint("##search", "Search artists, songs or albums", g.query, sizeof g.query)) {
    g.queryEditedAt = ImGui::GetTime();
    if (g.route.view != View::Search) Go({View::Search});
  }
  g.searchActive = ImGui::IsItemActive();
  if (g.searchActive && ImGui::IsKeyPressed(ImGuiKey_Enter)) {
    catalog::Search(g.query);
    g.queryEditedAt = -1;
  }
  if (g.searchActive && ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    g.query[0] = 0;
    catalog::Search("");
    g.queryEditedAt = -1;
    ImGui::SetWindowFocus(nullptr);
  }
  g.chrome.holes[0] = ToRect(sMin, sMax);
}

// --- Sidebar -----------------------------------------------------------------------------------

// Shown above the site link only when there is something to say: an update ready to install, or
// the answer to a check made from Settings.
void UpdateNotice(ImDrawList* dl, const Fonts& f, ImVec2 pos, float width) {
  using update::State;
  if (!update::Available()) return;
  const State state = update::GetState();
  const bool manual = update::LastCheckManual();
  const double age = update::StateAge();
  const std::string& version = update::AvailableVersion();
  std::string text;
  const bool ready = state == State::Ready;
  if (ready) text = "som " + version + " is ready" + kDot + "Restart";
  else if (manual && state == State::Checking) text = "Checking for updates\xE2\x80\xA6";
  else if (manual && state == State::Downloading) text = "Downloading som " + version + "\xE2\x80\xA6";
  else if (manual && state == State::UpToDate && age < 5) text = "som is up to date";
  else if (manual && state == State::Failed && age < 6) text = "Couldn't check for updates";
  if (text.empty()) return;
  if (!ready) {
    draw::TextEllipsis(dl, f.micro, Fs(f.micro), pos, Ink(ink::kSecondary), text.c_str(), width);
    return;
  }
  dl->AddCircleFilled({pos.x - S(8), pos.y + Fs(f.micro) / 2}, S(2.5f), Ink(1), 12);
  if (LinkText(dl, "##update", f.micro, Fs(f.micro), pos, text, width, 0.9f)) {
    update::RelaunchAfterInstall();
    PostMessageW(g.hwnd, WM_CLOSE, 0, 0);
  }
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Install the update and reopen som");
}

void Sidebar(ImDrawList* dl, const Fonts& f, const Frame& fr) {
  const float side = fr.side, bottom = fr.H - fr.bar;
  // The reference's wisp of violet low in the corner, under everything else here.
  draw::Wisp(dl, {0, bottom - S(170)}, {side, bottom - S(40)}, g.auroraPhase, 0.3f, true);
  dl->AddLine({side - 0.5f, 0}, {side - 0.5f, bottom}, col::kLineSubtle);

  // Wordmark, vertically centred on the top bar.
  const float wm = Fs(f.wordmark);
  const ImVec2 wp{S(28), std::floor((fr.top - wm) / 2) + S(1)};
  Heading(dl, f.wordmark, tk::type::kWordmark, wp, Ink(1), "som");
  const float ww = draw::TrackedWidth(f.wordmark, wm, "som", wm * tk::type::kWordmark.tracking);
  dl->AddText(f.micro, Fs(f.micro), {wp.x + ww + S(2), wp.y + S(4)}, Ink(1), "\xE2\x84\xA2");

  const float x = S(16), w = side - S(32), h = S(tk::size::kNav);
  float y = fr.top + S(20);
  struct Nav { const char* label; Icon icon, selected; View view; };
  const Nav nav[] = {{"Home", Icon::Home, Icon::HomeFilled, View::Home},
                     {"Discover", Icon::Discover, Icon::DiscoverFilled, View::Discover},
                     {"Artists", Icon::Artists, Icon::ArtistsFilled, View::Artists},
                     {"Library", Icon::Library, Icon::LibraryFilled, View::Library}};
  for (const Nav& n : nav) {
    ImGui::PushID(n.label);
    const ImVec2 a{x, y}, b{x + w, y + h};
    const Hit hit = HitArea("##nav", a, b - a);
    const bool on = Section(g.route.view) == n.view;
    if (on) dl->AddRectFilled(a, b, draw::Mix(theme::kSurface3, theme::kSurface4, 0.25f * hit.hover), S(tk::radius::kMd));
    else if (hit.hover > 0.001f) dl->AddRectFilled(a, b, Ink(ink::kHover * hit.hover), S(tk::radius::kMd));
    const ImU32 fg = Ink(on ? 1.0f : ink::kSecondary + (1 - ink::kSecondary) * hit.hover);
    draw::DrawIcon(dl, on ? n.selected : n.icon, {x + S(22), y + h / 2}, S(tk::size::kIcon), on ? Accent() : fg);
    dl->AddText(f.label, Fs(f.label), {x + S(46), y + (h - Fs(f.label)) / 2}, fg, n.label);
    if (hit.pressed) Go({n.view});
    ImGui::PopID();
    y += h + S(6);
  }

  y += S(14);
  dl->AddLine({x + S(12), y}, {x + w - S(12), y}, col::kLineSubtle);
  y += S(16);
  struct Item { const char* id; const char* label; Icon icon; };
  const Item items[] = {{"##settings", "Settings", Icon::Settings}, {"##logout", "Log out", Icon::LogOut}};
  for (const Item& item : items) {
    const ImVec2 a{x, y}, b{x + w, y + S(38)};
    const Hit hit = HitArea(item.id, a, b - a);
    if (hit.hover > 0.001f) dl->AddRectFilled(a, b, Ink(ink::kHover * hit.hover), S(tk::radius::kMd));
    const ImU32 fg = Ink(ink::kSecondary + (1 - ink::kSecondary) * hit.hover);
    draw::DrawIcon(dl, item.icon, {x + S(22), y + S(19)}, S(18), fg);
    dl->AddText(f.body, Fs(f.body), {x + S(46), y + (S(38) - Fs(f.body)) / 2}, fg, item.label);
    if (hit.pressed) {
      if (item.icon == Icon::Settings) g.openSettings = true;
      else LogOut();
    }
    y += S(40);
  }

  const float fx = x + S(12), fy = bottom - S(30);
  UpdateNotice(dl, f, {fx, fy - S(22)}, w - S(12));
  if (LinkText(dl, "##site", f.micro, Fs(f.micro), {fx, fy}, "som.vufh.dev", w, 0.9f)) OpenUrl("https://som.vufh.dev");
}

// --- Login -------------------------------------------------------------------------------------
// The gate in front of the player: shown at startup until sign-in succeeds. While it is up the
// rest of the interface (sidebar, catalog, transport) is never drawn, so nothing plays before
// login. Credentials are checked directly against the Supabase project's auth (password grant).
// The password is never stored; the email is remembered only to prefill the next launch.

void SubmitLogin() {
  if (g.loginBusy) return;
  if (!g.loginUser[0] || !g.loginPass[0]) {
    g.loginError = "Enter both your email and your password.";
    return;
  }
  const std::string anonKey = net::SupabaseAnonKey();
  if (anonKey.empty()) {
    g.loginError = "Sign-in isn't configured in this build.";
    return;
  }
  g.loginBusy = true;
  g.loginError.clear();
  const std::string body = "{\"email\":" + json::Quote(g.loginUser) + ",\"password\":" + json::Quote(g.loginPass) + "}";
  net::Post(net::SupabaseUrl() + "/auth/v1/token?grant_type=password", body, [](net::Response& r) {
    g.loginBusy = false;
    if (r.status == 200) {
      g.loggedIn = true;
      g.app->settings.email = g.loginUser;
      SaveSettings(g.app->settings);
      memset(g.loginPass, 0, sizeof g.loginPass);
      return;
    }
    bool ok = false;
    const json::Value root = json::Value::Parse(r.body, &ok);
    // GoTrue reports errors as {error_code, msg} (newer) or {error, error_description} (older).
    const std::string code = ok ? root["error_code"].Str() : "";
    const std::string legacy = ok ? root["error"].Str() : "";
    std::string message = ok ? root["msg"].Str() : "";
    if (message.empty() && ok) message = root["error_description"].Str();
    g.loginError = r.status == 0 ? "Couldn't reach som. Check your connection and try again."
                 : code == "invalid_credentials" || legacy == "invalid_grant" ? "Invalid email or password."
                 : code == "email_not_confirmed" ? "Confirm your email address, then sign in."
                 : r.status == 429 ? "Too many sign-in attempts. Wait a moment and try again."
                 : !message.empty() ? message
                 : "Sign-in is unavailable right now. Try again.";
  }, anonKey);
}

void LoginScreen(ImDrawList* dl, const Fonts& f, ImVec2 min, ImVec2 max) {
  dl->AddRectFilled(min, max, theme::kBg);
  draw::Aurora(dl, min, {max.x, min.y + S(340)}, g.auroraPhase, 1.0f);
  const float W = max.x - min.x;
  const float cw = S(340);
  const float x = min.x + (W - cw) / 2;
  float y = min.y + std::floor((max.y - min.y) / 2) - S(220);

  const float wm = Fs(f.wordmark);
  const float tracking = wm * tk::type::kWordmark.tracking;
  const float ww = draw::TrackedWidth(f.wordmark, wm, "som", tracking);
  Heading(dl, f.wordmark, tk::type::kWordmark, {x + (cw - ww) / 2, y}, Ink(1), "som");
  dl->AddText(f.micro, Fs(f.micro), {x + (cw + ww) / 2 + S(2), y + S(4)}, Ink(1), "\xE2\x84\xA2");
  y += wm + S(36);

  const char* title = "Sign in";
  Heading(dl, f.title, tk::type::kTitle, {x + (cw - draw::TextWidth(f.title, Fs(f.title), title)) / 2, y}, Ink(1), title);
  y += Fs(f.title) + S(8);
  const char* sub = "Enter your account to start listening.";
  dl->AddText(f.meta, Fs(f.meta), {x + (cw - draw::TextWidth(f.meta, Fs(f.meta), sub)) / 2, y}, Ink(ink::kSecondary), sub);
  y += Fs(f.meta) + S(36);

  const float fieldH = S(tk::size::kField);
  auto field = [&](const char* label, const char* id, const char* hint, char* buf, size_t n,
                   ImGuiInputTextFlags flags, bool& wasActive, bool focus) {
    dl->AddText(f.caption, Fs(f.caption), {x + S(4), y}, Ink(ink::kSecondary), label);
    y += Fs(f.caption) + S(8);
    const ImVec2 a{x, y}, b{x + cw, y + fieldH};
    const float amt = Anim(ImGui::GetID((std::string(id) + "#ring").c_str()), wasActive ? 1.0f : 0.0f);
    dl->AddRectFilled(a, b, theme::kSurface2, fieldH / 2);
    dl->AddRect(a, b, Ink(ink::kLine + 0.3f * amt), fieldH / 2, 0, S(1));
    ImGui::SetCursorScreenPos({a.x + S(20), y + (fieldH - (Fs(f.body) + S(12))) / 2});
    ImGui::SetNextItemWidth(cw - S(40));
    if (focus) { ImGui::SetKeyboardFocusHere(); g.loginFocusUser = false; }
    ImGui::InputTextWithHint(id, hint, buf, n, flags);
    wasActive = ImGui::IsItemActive();
    y += fieldH + S(18);
  };

  field("Email", "##loginuser", "you@example.com", g.loginUser, sizeof g.loginUser, g.loginBusy ? ImGuiInputTextFlags_ReadOnly : 0, g.loginActiveUser, g.loginFocusUser);
  field("Password", "##loginpass", "Your password", g.loginPass, sizeof g.loginPass,
        (g.loginBusy ? ImGuiInputTextFlags_ReadOnly : 0) | ImGuiInputTextFlags_Password, g.loginActivePass, false);

  float errorH = 0;
  if (!g.loginError.empty()) {
    dl->AddText(f.meta, Fs(f.meta), {x + S(4), y - S(4)}, col::kDanger, g.loginError.c_str(), nullptr, cw - S(8));
    errorH = f.meta->CalcTextSizeA(Fs(f.meta), FLT_MAX, cw - S(8), g.loginError.c_str()).y;
  }
  y += std::max(S(24), errorH + S(10));

  // Sign in: a full-width primary button.
  const ImVec2 a{x, y}, b{x + cw, y + fieldH};
  const Hit h = HitArea("##loginsubmit", a, b - a);
  const char* label = g.loginBusy ? "Signing in\xE2\x80\xA6" : "Sign in";
  dl->AddRectFilled(a, b, g.loginBusy ? theme::kSurface3 : Accent(1.0f - 0.12f * h.hover), fieldH / 2);
  const float lw = draw::TextWidth(f.label, Fs(f.label), label);
  dl->AddText(f.label, Fs(f.label), {x + (cw - lw) / 2, y + (fieldH - Fs(f.label)) / 2}, g.loginBusy ? Ink(ink::kSecondary) : OnAccent(), label);
  if (g.loginBusy) g.animating = true; // keep repainting; the reply arrives on the net wake message
  const bool enter = (g.loginActiveUser || g.loginActivePass) && ImGui::IsKeyPressed(ImGuiKey_Enter);
  if (!g.loginBusy && (h.pressed || enter)) SubmitLogin();
}

// --- Content building blocks -------------------------------------------------------------------

struct Layout { float x, y, w; };

// The page tabs from the reference, at the top of each top-level page.
void Chips(ImDrawList* dl, const Fonts& f, Layout& l) {
  struct Chip { const char* label; View view; };
  const Chip chips[] = {{"Home", View::Home}, {"Discover", View::Discover}, {"Artists", View::Artists}, {"Library", View::Library}};
  const float h = S(tk::size::kControl) - S(2);
  float x = l.x;
  for (const Chip& c : chips) {
    ImGui::PushID(c.label);
    const float w = draw::TextWidth(f.label, Fs(f.label), c.label) + S(40);
    const Hit hit = HitArea("##chip", {x, l.y}, {w, h});
    const bool on = Section(g.route.view) == c.view;
    const ImU32 fill = on ? theme::kSurface4 : draw::Mix(theme::kSurface2, theme::kSurface3, hit.hover);
    dl->AddRectFilled({x, l.y}, {x + w, l.y + h}, fill, h / 2);
    dl->AddText(f.label, Fs(f.label), {x + S(20), l.y + (h - Fs(f.label)) / 2}, Ink(on ? 1.0f : ink::kSecondary + (1 - ink::kSecondary) * hit.hover), c.label);
    if (hit.pressed) Go({c.view});
    ImGui::PopID();
    x += w + S(10);
  }
  l.y += h + S(32);
}

// Back and forward, at the top of album, artist, search and collection pages.
void NavArrows(ImDrawList* dl, Layout& l) {
  const float c = S(17);
  for (int i = 0; i < 2; ++i) {
    const bool enabled = i == 0 ? !g.back.empty() : !g.forward.empty();
    const ImVec2 center{l.x + c + i * S(44), l.y + c};
    dl->AddCircleFilled(center, c, enabled ? theme::kSurface2 : theme::kSurface, 32);
    if (IconButton(dl, i == 0 ? "##back" : "##forward", i == 0 ? Icon::ChevronLeft : Icon::ChevronRight, center, c * 2, S(16), 0.8f, false, enabled)) {
      if (i == 0) Back(); else Forward();
    }
  }
  l.y += 2 * c + S(28);
}

void PageTop(ImDrawList* dl, const Fonts& f, Layout& l) {
  if (TopLevel(g.route.view)) Chips(dl, f, l);
  else NavArrows(dl, l);
}

// A section heading with an optional action at its right: an outline pill ("Play all") or a
// chevron that opens the whole section. Returns true when the action was pressed.
bool SectionTitle(ImDrawList* dl, const Fonts& f, Layout& l, const char* title, const char* pill = nullptr, bool chevron = false, const char* note = nullptr) {
  const float h = PillHeight();
  ImGui::PushID(title);
  bool pressed = false;
  float right = l.x + l.w;
  if (pill) {
    const float pw = PillWidth(f.label, pill, false);
    pressed = Pill(dl, "##sectionpill", f.label, {right - pw, l.y}, pill, PillKind::Outline);
    right -= pw + S(16);
  } else if (chevron) {
    pressed = IconButton(dl, "##sectionmore", Icon::ChevronRight, {right - S(12), l.y + h / 2}, S(36), S(20), 0.9f);
    right -= S(40);
  }
  ImGui::PopID();
  Heading(dl, f.display, tk::type::kDisplay, {l.x, l.y + (h - Fs(f.display)) / 2}, Ink(1), title, right - l.x);
  l.y += h + S(note ? 2.0f : 14.0f);
  if (note) {
    dl->AddText(f.meta, Fs(f.meta), {l.x, l.y}, Ink(ink::kSecondary), note);
    l.y += Fs(f.meta) + S(16);
  }
  return pressed;
}

// The big title of a collection or search page, with a meta line under it.
void PageTitle(ImDrawList* dl, const Fonts& f, Layout& l, const char* title, const char* subtitle) {
  Heading(dl, f.hero, tk::type::kHero, {l.x, l.y}, Ink(1), title, l.w);
  l.y += Fs(f.hero) + S(8);
  if (subtitle) {
    dl->AddText(f.body, Fs(f.body), {l.x, l.y}, Ink(ink::kSecondary), subtitle);
    l.y += Fs(f.body) + S(4);
  }
  l.y += S(24);
}

void Skeleton(ImDrawList* dl, Layout& l, int rows) {
  g.animating = true;
  const float pulse = 0.035f + 0.02f * (0.5f + 0.5f * std::sin(Time() * 3.0f));
  for (int i = 0; i < rows; ++i) {
    dl->AddRectFilled({l.x, l.y + S(8)}, {l.x + S(56), l.y + S(64)}, Ink(pulse), S(tk::radius::kSm));
    dl->AddRectFilled({l.x + S(72), l.y + S(20)}, {l.x + S(72) + l.w * (0.22f + 0.07f * (i % 3)), l.y + S(32)}, Ink(pulse), S(4));
    dl->AddRectFilled({l.x + S(72), l.y + S(40)}, {l.x + S(72) + l.w * (0.12f + 0.05f * (i % 2)), l.y + S(50)}, Ink(pulse * 0.8f), S(4));
    l.y += S(72);
  }
}

// A quiet failure message with a retry button. Returns true when retry was pressed.
bool ErrorBlock(ImDrawList* dl, const Fonts& f, Layout& l, const char* message) {
  dl->AddText(f.bodyStrong, Fs(f.bodyStrong), {l.x, l.y}, Ink(1), message);
  l.y += Fs(f.bodyStrong) + S(6);
  dl->AddText(f.meta, Fs(f.meta), {l.x, l.y}, Ink(ink::kSecondary), "Check your connection, then try again.");
  l.y += Fs(f.meta) + S(16);
  ImGui::PushID(message);
  const bool retry = Pill(dl, "##retry", f.label, {l.x, l.y}, "Try again", PillKind::Outline, true, Icon::Repeat);
  ImGui::PopID();
  l.y += PillHeight() + S(32);
  return retry;
}

void EmptyState(ImDrawList* dl, const Fonts& f, Layout& l, Icon icon, const char* title, const char* body) {
  l.y += S(48);
  const float cx = l.x + l.w / 2;
  draw::DrawIcon(dl, icon, {cx, l.y + S(20)}, S(40), Ink(ink::kTertiary));
  l.y += S(64);
  const float tw = draw::TextWidth(f.title, Fs(f.title), title);
  dl->AddText(f.title, Fs(f.title), {cx - tw / 2, l.y}, Ink(1), title);
  l.y += Fs(f.title) + S(8);
  const float bw = draw::TextWidth(f.body, Fs(f.body), body);
  dl->AddText(f.body, Fs(f.body), {cx - bw / 2, l.y}, Ink(ink::kSecondary), body);
  l.y += Fs(f.body) + S(48);
}

struct TableOptions {
  bool art = true;
  bool album = true;
  bool trackNumbers = false;
  size_t limit = 1000;
};

// Song rows: # / title & artist / album / like / time / menu. Double-click (or the number) plays
// from that row with the rest of the list queued; right-click (or the dots) opens the song menu.
void SongTable(ImDrawList* dl, const Fonts& f, Layout& l, const char* id, const std::vector<Song>& songs, const TableOptions& o) {
  ImGui::PushID(id);
  const bool wideAlbum = o.album && l.w >= S(600);
  const float colAlbum = l.x + l.w * 0.55f;
  const float colLike = l.x + l.w - S(120), timeRight = l.x + l.w - S(46);
  const float textX = l.x + (o.art ? S(98) : S(56));
  const ImU32 head = Ink(ink::kTertiary);
  dl->AddText(f.caption, Fs(f.caption), {l.x + S(16), l.y}, head, "#");
  dl->AddText(f.caption, Fs(f.caption), {textX, l.y}, head, "Title");
  if (wideAlbum) dl->AddText(f.caption, Fs(f.caption), {colAlbum, l.y}, head, "Album");
  const float timeLabelW = draw::TextWidth(f.caption, Fs(f.caption), "Time");
  dl->AddText(f.caption, Fs(f.caption), {timeRight - timeLabelW, l.y}, head, "Time");
  l.y += Fs(f.caption) + S(10);
  dl->AddLine({l.x, l.y}, {l.x + l.w, l.y}, col::kLineSubtle);
  l.y += S(8);

  const float rowH = o.art ? S(60) : S(52);
  const size_t count = std::min(songs.size(), o.limit);
  for (size_t i = 0; i < count; ++i) {
    const Song& s = songs[i];
    if (o.trackNumbers && s.discCount > 1 && (i == 0 || songs[i - 1].discNumber != s.discNumber)) {
      char disc[16];
      snprintf(disc, sizeof disc, "Disc %d", s.discNumber);
      dl->AddText(f.caption, Fs(f.caption), {l.x + S(16), l.y + S(12)}, Ink(ink::kTertiary), disc);
      l.y += S(34);
    }
    ImGui::PushID((int)i);
    const ImVec2 a{l.x, l.y}, b{l.x + l.w, l.y + rowH};
    const Hit row = HitArea("##row", a, b - a, true);
    const float hover = RegionHover("##rowhover", a, b); // holds while the heart or the dots are hovered
    const bool current = IsCurrent(s.id);
    if (current) dl->AddRectFilled(a, b, Accent(0.10f), S(tk::radius::kMd));
    const float bg = g.selected == s.id && !current ? ink::kPress : ink::kHover * hover;
    if (bg > 0.001f) dl->AddRectFilled(a, b, Ink(bg), S(tk::radius::kMd));

    // Number, a play glyph on hover, or live bars for the song that is playing.
    const ImVec2 numC{l.x + S(20), l.y + rowH / 2};
    if (current && Playing() && hover < 0.5f) {
      draw::Waveform(dl, numC - ImVec2(S(7), 0), S(14), S(2), S(2), 4, Time(), true, Accent());
    } else if (hover >= 0.5f) {
      draw::DrawIcon(dl, current && Playing() ? Icon::Pause : Icon::Play, numC, S(14), Ink(1));
    } else {
      char n[8];
      snprintf(n, sizeof n, "%d", o.trackNumbers && s.trackNumber ? s.trackNumber : (int)i + 1);
      const float nw = draw::TextWidth(f.meta, Fs(f.meta), n);
      dl->AddText(f.meta, Fs(f.meta), numC - ImVec2(nw / 2, Fs(f.meta) / 2), current ? Accent() : Ink(ink::kSecondary), n);
    }

    if (o.art) Art(dl, s.artwork, s.albumId, {l.x + S(44), l.y + (rowH - S(42)) / 2}, S(42), S(tk::radius::kSm));
    const float textW = (wideAlbum ? colAlbum : colLike) - textX - S(16);
    const float titleTop = l.y + rowH / 2 - S(19);
    const float badge = s.explicit_ ? S(19) : 0;
    const float titleW = std::min(draw::TextWidth(f.bodyStrong, Fs(f.bodyStrong), s.title.c_str()), textW - badge);
    draw::TextEllipsis(dl, f.bodyStrong, Fs(f.bodyStrong), {textX, titleTop}, current ? Accent() : Ink(1), s.title.c_str(), textW - badge);
    if (s.explicit_) ExplicitBadge(dl, f, {textX + titleW + S(6), titleTop + S(2)}, S(13));
    if (LinkText(dl, "##artist", f.meta, Fs(f.meta), {textX, titleTop + S(21)}, s.artist, textW, ink::kSecondary) && s.artistId)
      Go({View::Artist, s.artistId});
    if (wideAlbum && LinkText(dl, "##album", f.meta, Fs(f.meta), {colAlbum, l.y + (rowH - Fs(f.meta)) / 2}, AlbumTitle(s.album), colLike - colAlbum - S(16), ink::kSecondary) && s.albumId)
      Go({View::Album, s.albumId});

    const bool liked = library::IsLiked(s.id);
    if (liked || hover > 0.01f) {
      const ImVec2 hc{colLike + S(20), l.y + rowH / 2};
      const Hit heart = HitArea("##like", hc - ImVec2(S(16), S(16)), {S(32), S(32)});
      draw::DrawIcon(dl, liked ? Icon::HeartFilled : Icon::Heart, hc, S(17) * (heart.held ? 0.9f : 1.0f),
                     liked ? Accent() : Ink((0.5f + 0.5f * heart.hover) * hover));
      if (heart.pressed) library::ToggleLike(s);
    }
    const std::string time = Clock(s.durationMs / 1000.0);
    const float tw = draw::TextWidth(f.meta, Fs(f.meta), time.c_str());
    dl->AddText(f.meta, Fs(f.meta), {timeRight - tw, l.y + (rowH - Fs(f.meta)) / 2}, Ink(ink::kSecondary), time.c_str());
    if (hover > 0.01f && IconButton(dl, "##more", Icon::Ellipsis, {l.x + l.w - S(22), l.y + rowH / 2}, S(32), S(18), ink::kSecondary * hover)) OpenSongMenu(s);

    if (row.pressed) {
      g.selected = s.id;
      if (ImGui::GetMousePos().x < l.x + S(40)) PlayFrom(songs, (int)i);
    }
    if (row.doubleClicked) g.app->player.Play(songs, (int)i);
    if (row.rightClicked) OpenSongMenu(s);
    ImGui::PopID();
    l.y += rowH + S(2);
  }
  ImGui::PopID();
}

// The reference's "For you" list: songs in one or two columns, artwork, title, a meta line and a
// menu button. A click plays from that song with the whole list queued.
void TrackGrid(ImDrawList* dl, const Fonts& f, Layout& l, const char* id, const std::vector<Song>& songs, size_t limit) {
  ImGui::PushID(id);
  const size_t count = std::min(limit, songs.size());
  const int cols = l.w >= S(tk::layout::kTwoColumns) ? 2 : 1;
  const float gap = S(40), colW = (l.w - gap * (cols - 1)) / cols;
  const int perCol = (int)((count + cols - 1) / cols);
  const float rowH = S(tk::size::kRow), art = S(tk::size::kArtMd);
  for (size_t i = 0; i < count; ++i) {
    const Song& s = songs[i];
    const int column = (int)i / std::max(perCol, 1), row = (int)i % std::max(perCol, 1);
    const ImVec2 p{l.x + column * (colW + gap), l.y + row * rowH};
    ImGui::PushID((int)i);
    const ImVec2 ra = p - ImVec2(S(8), 0), rb = p + ImVec2(colW + S(8), rowH);
    const Hit hit = HitArea("##row", ra, {rb.x - ra.x - S(44), rowH});
    const float hover = RegionHover("##rowhover", ra, rb);
    const bool current = IsCurrent(s.id), playing = current && Playing();
    if (current) dl->AddRectFilled(ra, rb, Accent(0.10f), S(tk::radius::kMd));
    if (hover > 0.001f) dl->AddRectFilled(ra, rb, Ink(ink::kHover * hover), S(tk::radius::kMd));

    const ImVec2 ap{p.x, p.y + (rowH - art) / 2};
    Art(dl, s.artwork, s.albumId, ap, art, S(tk::radius::kSm));
    const float overlay = std::max(playing ? 1.0f : 0.0f, hit.hover);
    if (overlay > 0.01f) {
      dl->AddRectFilled(ap, ap + ImVec2(art, art), draw::WithAlpha(col::kScrim, overlay), S(tk::radius::kSm));
      const ImVec2 c = ap + ImVec2(art, art) * 0.5f;
      if (playing && hit.hover < 0.5f) draw::Waveform(dl, c - ImVec2(S(9), 0), S(18), S(2.5f), S(2.5f), 4, Time(), true, Ink(1));
      else draw::DrawIcon(dl, playing ? Icon::Pause : Icon::Play, c + ImVec2(playing ? 0 : S(1), 0), S(20), Ink(overlay));
    }

    const float tx = ap.x + art + S(16), tw = p.x + colW - S(44) - tx;
    const float badge = s.explicit_ ? S(19) : 0;
    const float titleY = p.y + rowH / 2 - S(20);
    const float titleW = std::min(draw::TextWidth(f.bodyStrong, Fs(f.bodyStrong), s.title.c_str()), tw - badge);
    draw::TextEllipsis(dl, f.bodyStrong, Fs(f.bodyStrong), {tx, titleY}, current ? Accent() : Ink(1), s.title.c_str(), tw - badge);
    if (s.explicit_) ExplicitBadge(dl, f, {tx + titleW + S(6), titleY + S(2)}, S(13));
    draw::TextEllipsis(dl, f.meta, Fs(f.meta), {tx, titleY + S(23)}, Ink(ink::kSecondary), SongMeta(s).c_str(), tw);
    if (IconButton(dl, "##more", Icon::EllipsisVertical, {p.x + colW - S(14), p.y + rowH / 2}, S(32), S(20), 0.9f)) OpenSongMenu(s);
    if (hit.pressed) PlayFrom(songs, (int)i);
    if (hit.rightClicked) OpenSongMenu(s);
    ImGui::PopID();
  }
  l.y += perCol * rowH + S(40);
  ImGui::PopID();
}

// --- Library cards -----------------------------------------------------------------------------

struct LibraryArtist {
  int64_t id = 0, seed = 0;
  std::string name, artwork;
  int songs = 0;
};

// The artists in the listener's library (recently played, then liked), with a song count and the
// artwork of their latest song there.
std::vector<LibraryArtist> LibraryArtists() {
  std::vector<LibraryArtist> out;
  std::vector<std::vector<const Song*>> songs; // each artist's songs, latest first
  std::unordered_map<int64_t, size_t> index;
  std::unordered_set<int64_t> seen;
  auto add = [&](const Song& s) {
    if (!s.artistId) return;
    auto [it, fresh] = index.try_emplace(s.artistId, out.size());
    if (fresh) { out.push_back({s.artistId, s.albumId, s.artist, s.artwork, 0}); songs.emplace_back(); }
    if (seen.insert(s.id).second) { ++out[it->second].songs; songs[it->second].push_back(&s); }
  };
  for (const Song& s : library::Recent()) add(s);
  for (const Song& s : library::Liked()) add(s);
  // A compilation or a duet would give several artists the same cover: prefer one no earlier
  // artist shows.
  std::unordered_set<std::string> shown;
  for (size_t i = 0; i < out.size(); ++i) {
    for (const Song* s : songs[i])
      if (!shown.count(s->artwork)) { out[i].artwork = s->artwork; out[i].seed = s->albumId; break; }
    shown.insert(out[i].artwork);
  }
  return out;
}

struct Card {
  const char* id;
  const char* title;
  std::string subtitle;
  Icon icon;
  std::string artwork; // a photograph-like background, as in the reference
  int64_t seed = 0;
  bool aurora = false; // Recently Played: the violet swoosh instead of artwork
};

// One library card: artwork (or the aurora) under a dark fade, an icon at the top right, and the
// title and count at the bottom left. Returns true when pressed.
bool LibraryCard(ImDrawList* dl, const Fonts& f, const Card& c, ImVec2 a, ImVec2 b) {
  const float r = S(tk::radius::kLg);
  const Hit h = HitArea(c.id, a, b - a);
  const float w = b.x - a.x, ht = b.y - a.y;
  dl->AddRectFilled(a, b, c.aurora ? theme::kSurface : theme::kSurface2, r);
  if (c.aurora) {
    const int first = dl->VtxBuffer.Size;
    draw::Wisp(dl, a, b, g.auroraPhase, 1.0f, true);
    RoundMask(dl, first, a, b, r);
  } else if (!c.artwork.empty()) {
    float fade = 0;
    if (const ImTextureID tex = artwork::Get(c.artwork, w, &fade)) {
      // Cover the card, centred, and darken it so the white type and icon always read.
      const float span = ht / w;
      const ImVec2 uv0{0, (1 - span) / 2}, uv1{1, (1 + span) / 2};
      dl->AddImageRounded(tex, a, b, uv0, uv1, IM_COL32(150, 150, 150, (int)(255 * fade)), r);
    }
  }
  FadeUp(dl, a, b, r, IM_COL32(0, 0, 0, c.aurora ? 150 : 215), a.y + ht * 0.3f);
  if (h.hover > 0.001f) dl->AddRectFilled(a, b, Ink(ink::kHover * h.hover), r);
  dl->AddRect(a, b, Ink(ink::kHairline + (ink::kLine - ink::kHairline) * h.hover), r, 0, S(1));

  draw::DrawIcon(dl, c.icon, {b.x - S(26), a.y + S(26)}, S(tk::size::kIcon), Ink(1));
  const float pad = S(18);
  const float subY = b.y - pad - Fs(f.meta);
  draw::TextEllipsis(dl, f.meta, Fs(f.meta), {a.x + pad, subY}, Ink(ink::kSecondary), c.subtitle.c_str(), w - 2 * pad);
  draw::TextEllipsis(dl, f.headline, Fs(f.headline), {a.x + pad, subY - S(4) - Fs(f.headline)}, Ink(1), c.title, w - 2 * pad);
  return h.pressed;
}

void LibraryCards(ImDrawList* dl, const Fonts& f, Layout& l) {
  const std::vector<Song>& liked = library::Liked();
  const std::vector<Song>& recent = library::Recent();
  const std::vector<Album> albums = library::RecentAlbums();
  const std::vector<LibraryArtist> artists = LibraryArtists();
  const std::string likedArt = liked.empty() ? "" : liked.front().artwork;
  const std::string albumArt = albums.empty() ? "" : albums.front().artwork;
  // Each card gets its own picture where the library has enough of them.
  std::string artistArt;
  for (const LibraryArtist& a : artists) {
    if (artistArt.empty()) artistArt = a.artwork;
    if (a.artwork != albumArt && a.artwork != likedArt) { artistArt = a.artwork; break; }
  }

  const Card cards[] = {
    {"##cardliked", "Liked Songs", liked.empty() ? "No songs yet" : Count(liked.size(), "song", "songs"), Icon::Heart, likedArt, 0},
    {"##cardrecent", "Recently Played", recent.empty() ? "Nothing yet" : Count(recent.size(), "song", "songs"), Icon::History, "", 0, true},
    {"##cardalbums", "Albums", albums.empty() ? "None yet" : Count(albums.size(), "album", "albums"), Icon::Disc, albumArt, 0},
    {"##cardartists", "Artists", artists.empty() ? "None yet" : Count(artists.size(), "artist", "artists"), Icon::Artists, artistArt, 0},
  };
  const float gap = S(14);
  const int cols = std::clamp((int)((l.w + gap) / (S(150) + gap)), 2, 4);
  const float w = (l.w - gap * (cols - 1)) / cols;
  const float h = std::clamp(w * 0.76f, S(128), S(176));
  for (int i = 0; i < 4; ++i) {
    const ImVec2 a{l.x + (i % cols) * (w + gap), l.y + (i / cols) * (h + gap)};
    if (LibraryCard(dl, f, cards[i], a, a + ImVec2(w, h))) {
      switch (i) {
        case 0: Go({View::Liked}); break;
        case 1: Go({View::Recent}); break;
        case 2: Go({View::Library}); g.scrollToAlbums = true; break;
        case 3: Go({View::Artists}); break;
      }
    }
  }
  const int rows = (4 + cols - 1) / cols;
  l.y += rows * h + (rows - 1) * gap + S(44);
}

// Album cards; a card opens the album, its play badge plays it, right-click opens the album menu.
// `maxRows` 0 shows them all.
void AlbumGrid(ImDrawList* dl, const Fonts& f, Layout& l, const char* id, const std::vector<Album>& albums, int maxRows = 0) {
  if (albums.empty()) return;
  ImGui::PushID(id);
  const float gap = S(22);
  const int cols = std::max(2, (int)((l.w + gap) / (S(168) + gap)));
  const float tile = (l.w - gap * (cols - 1)) / cols;
  const float rowH = tile + S(54);
  const size_t count = maxRows > 0 ? std::min(albums.size(), (size_t)(maxRows * cols)) : albums.size();
  for (size_t i = 0; i < count; ++i) {
    const Album& a = albums[i];
    ImGui::PushID((int)i);
    const ImVec2 p{l.x + (i % cols) * (tile + gap), l.y + (i / cols) * (rowH + gap)};
    const Hit card = HitArea("##card", p, {tile, rowH}, true);
    const float lift = S(4) * card.hover;
    const ImVec2 cp = p - ImVec2(0, lift);
    if (card.hover > 0.01f) dl->AddRectFilled(cp + ImVec2(S(6), S(14)), cp + ImVec2(tile - S(6), tile + S(10)), IM_COL32(0, 0, 0, (int)(150 * card.hover)), S(12));
    Art(dl, a.artwork, a.id, cp, tile, S(tk::radius::kMd));
    const ImVec2 badgeC = cp + ImVec2(tile - S(28), tile - S(28));
    const Hit badge = HitArea("##play", badgeC - ImVec2(S(20), S(20)), {S(40), S(40)});
    const bool current = Playing() && g.app->player.Current() && g.app->player.Current()->albumId == a.id;
    PlayBadge(dl, badgeC, std::max(current ? 1.0f : 0.0f, std::max(card.hover, badge.hover)), current);
    const std::string title = AlbumTitle(a.title);
    draw::TextEllipsis(dl, f.label, Fs(f.label), {p.x, p.y + tile + S(12)}, Ink(1), title.c_str(), tile);
    const std::string sub = a.artist + (a.releaseDate.empty() ? "" : kDot + Year(a.releaseDate));
    draw::TextEllipsis(dl, f.meta, Fs(f.meta), {p.x, p.y + tile + S(32)}, Ink(ink::kSecondary), sub.c_str(), tile);
    if (badge.pressed) PlayAlbum(a.id);
    else if (card.pressed) Go({View::Album, a.id});
    if (card.rightClicked || badge.rightClicked) OpenAlbumMenu(a);
    ImGui::PopID();
  }
  const int rows = ((int)count + cols - 1) / cols;
  l.y += rows * rowH + (rows - 1) * gap + S(40);
  ImGui::PopID();
}

// One row of song cards, as many as fit. A click plays from that song with the whole list queued.
void SongCards(ImDrawList* dl, const Fonts& f, Layout& l, const char* id, const std::vector<Song>& songs) {
  ImGui::PushID(id);
  const float gap = S(20);
  const int cols = std::max(2, (int)((l.w + gap) / (S(132) + gap)));
  const float tile = (l.w - gap * (cols - 1)) / cols;
  const size_t count = std::min(songs.size(), (size_t)cols);
  for (size_t i = 0; i < count; ++i) {
    const Song& s = songs[i];
    ImGui::PushID((int)i);
    const ImVec2 p{l.x + i * (tile + gap), l.y};
    const Hit card = HitArea("##card", p, {tile, tile + S(50)});
    const bool current = IsCurrent(s.id), playing = current && Playing();
    Art(dl, s.artwork, s.albumId, p, tile, S(tk::radius::kMd));
    const float overlay = std::max(playing ? 1.0f : 0.0f, card.hover);
    if (overlay > 0.01f) {
      dl->AddRectFilled(p, p + ImVec2(tile, tile), draw::WithAlpha(col::kScrim, overlay * 0.8f), S(tk::radius::kMd));
      const ImVec2 c = p + ImVec2(tile, tile) * 0.5f;
      if (playing && card.hover < 0.5f) draw::Waveform(dl, c - ImVec2(S(12), 0), S(24), S(3), S(4), 4, Time(), true, Accent());
      else draw::DrawIcon(dl, playing ? Icon::Pause : Icon::Play, c + ImVec2(playing ? 0 : S(1), 0), S(28), Ink(overlay));
    }
    draw::TextEllipsis(dl, f.label, Fs(f.label), {p.x, p.y + tile + S(12)}, current ? Accent() : Ink(1), s.title.c_str(), tile);
    draw::TextEllipsis(dl, f.meta, Fs(f.meta), {p.x, p.y + tile + S(32)}, Ink(ink::kSecondary), s.artist.c_str(), tile);
    if (card.pressed) PlayFrom(songs, (int)i);
    if (card.rightClicked) OpenSongMenu(s);
    ImGui::PopID();
  }
  l.y += tile + S(50) + S(40);
  ImGui::PopID();
}

void ArtistChips(ImDrawList* dl, const Fonts& f, Layout& l, const std::vector<ArtistRef>& artists) {
  ImGui::PushID("artists");
  float x = l.x;
  const float h = S(tk::size::kControl);
  for (size_t i = 0; i < artists.size(); ++i) {
    const ArtistRef& a = artists[i];
    const float w = draw::TextWidth(f.label, Fs(f.label), a.name.c_str()) + S(62);
    if (x + w > l.x + l.w && x > l.x) { x = l.x; l.y += h + S(10); }
    ImGui::PushID((int)i);
    const Hit hit = HitArea("##chip", {x, l.y}, {w, h});
    dl->AddRectFilled({x, l.y}, {x + w, l.y + h}, draw::Mix(theme::kSurface2, theme::kSurface3, hit.hover), h / 2);
    const ImVec2 c{x + S(21), l.y + h / 2};
    dl->AddCircleFilled(c, S(13), theme::kSurface4, 24);
    char initial[2] = {a.name.empty() ? '?' : (char)toupper((unsigned char)a.name[0]), 0};
    const float iw = draw::TextWidth(f.caption, Fs(f.caption), initial);
    dl->AddText(f.caption, Fs(f.caption), c - ImVec2(iw / 2, Fs(f.caption) / 2), Ink(1), initial);
    dl->AddText(f.label, Fs(f.label), {x + S(42), l.y + (h - Fs(f.label)) / 2}, Ink(1), a.name.c_str());
    if (hit.pressed) Go({View::Artist, a.id});
    ImGui::PopID();
    x += w + S(10);
  }
  l.y += h + S(40);
  ImGui::PopID();
}

// Round portraits (the artwork of their latest song in the library) with name and song count.
void ArtistGrid(ImDrawList* dl, const Fonts& f, Layout& l, const std::vector<LibraryArtist>& artists) {
  ImGui::PushID("artistgrid");
  const float gap = S(24);
  const int cols = std::max(2, (int)((l.w + gap) / (S(150) + gap)));
  const float tile = (l.w - gap * (cols - 1)) / cols;
  const float rowH = tile + S(58);
  for (size_t i = 0; i < artists.size(); ++i) {
    const LibraryArtist& a = artists[i];
    ImGui::PushID((int)i);
    const ImVec2 p{l.x + (i % cols) * (tile + gap), l.y + (i / cols) * (rowH + gap)};
    const Hit card = HitArea("##artist", p, {tile, rowH});
    const ImVec2 cp = p - ImVec2(0, S(3) * card.hover);
    Art(dl, a.artwork, a.seed, cp, tile, tile / 2);
    dl->AddCircle(cp + ImVec2(tile, tile) * 0.5f, tile / 2, Ink(ink::kHairline + 0.25f * card.hover), 64, S(1));
    const float nw = std::min(draw::TextWidth(f.label, Fs(f.label), a.name.c_str()), tile);
    draw::TextEllipsis(dl, f.label, Fs(f.label), {p.x + (tile - nw) / 2, p.y + tile + S(14)}, Ink(1), a.name.c_str(), tile);
    const std::string sub = Count((size_t)a.songs, "song", "songs");
    const float sw = draw::TextWidth(f.meta, Fs(f.meta), sub.c_str());
    dl->AddText(f.meta, Fs(f.meta), {p.x + (tile - sw) / 2, p.y + tile + S(34)}, Ink(ink::kSecondary), sub.c_str());
    if (card.pressed) Go({View::Artist, a.id});
    ImGui::PopID();
  }
  const int rows = ((int)artists.size() + cols - 1) / cols;
  l.y += rows * rowH + std::max(0, rows - 1) * gap + S(40);
  ImGui::PopID();
}

// --- Views -------------------------------------------------------------------------------------

// For you: the top songs of the artists in the listener's library, taken in turn so no one artist
// fills the list, leaving out what they played most recently. Empty without any history (Home then
// shows the charts); `loading` while those artists' pages are still on their way.
std::vector<Song> ForYou(size_t count, bool& loading) {
  loading = false;
  std::vector<std::vector<Song>> lists;
  int asked = 0;
  for (const LibraryArtist& a : LibraryArtists()) {
    if (lists.size() >= 4 || asked++ >= 6) break;
    const ArtistPage& page = catalog::GetArtist(a.id);
    if (page.state == Load::Ready && !page.songs.empty()) lists.push_back(page.songs);
    else if (page.state == Load::Idle || page.state == Load::Loading) loading = true;
  }
  std::unordered_set<int64_t> skip;
  const std::vector<Song>& recent = library::Recent();
  for (size_t i = 0; i < recent.size() && i < 12; ++i) skip.insert(recent[i].id);
  std::vector<Song> out;
  for (size_t round = 0; out.size() < count; ++round) {
    bool any = false;
    for (const std::vector<Song>& list : lists) {
      if (round >= list.size() || out.size() >= count) continue;
      any = true;
      if (skip.insert(list[round].id).second) out.push_back(list[round]);
    }
    if (!any) break;
  }
  return out;
}

void HomeView(ImDrawList* dl, const Fonts& f, Layout& l) {
  PageTop(dl, f, l);

  bool loading = false;
  const std::vector<Song> forYou = ForYou(8, loading);
  const Charts& top = catalog::GetTop();
  if (loading || !forYou.empty()) {
    if (SectionTitle(dl, f, l, "For you", loading ? nullptr : "Play all")) g.app->player.Play(forYou, 0);
    if (loading) Skeleton(dl, l, 4);
    else TrackGrid(dl, f, l, "foryou", forYou, 8);
  } else {
    // No listening history yet: the charts stand in.
    if (SectionTitle(dl, f, l, "Top songs", top.songsState == Load::Ready && !top.songs.empty() ? "Play all" : nullptr))
      g.app->player.Play(top.songs, 0);
    if (top.songsState == Load::Failed) {
      if (ErrorBlock(dl, f, l, "The charts didn't load.")) catalog::RetryTop();
    } else if (top.songsState != Load::Ready) {
      Skeleton(dl, l, 4);
    } else {
      const std::vector<Song> songs = top.songs;
      TrackGrid(dl, f, l, "topsongs", songs, 8);
    }
  }

  if (SectionTitle(dl, f, l, "Your library", nullptr, true)) Go({View::Library});
  LibraryCards(dl, f, l);

  const std::vector<Album> recentAlbums = library::RecentAlbums();
  if (!recentAlbums.empty()) {
    if (SectionTitle(dl, f, l, "Jump back in", nullptr, true)) { Go({View::Library}); g.scrollToAlbums = true; }
    AlbumGrid(dl, f, l, "recentalbums", recentAlbums, 1);
  }
  const std::vector<Song> recent = library::Recent();
  if (!recent.empty()) {
    if (SectionTitle(dl, f, l, "Recent songs", nullptr, true)) Go({View::Recent});
    SongCards(dl, f, l, "recentsongs", recent);
  }

  if (SectionTitle(dl, f, l, "Top albums", nullptr, true)) Go({View::Discover});
  if (top.albumsState == Load::Failed) {
    if (ErrorBlock(dl, f, l, "The album chart didn't load.")) catalog::RetryTop();
  } else if (top.albumsState != Load::Ready) {
    Skeleton(dl, l, 2);
  } else {
    const std::vector<Album> albums = top.albums;
    AlbumGrid(dl, f, l, "topalbums", albums, 2);
  }
}

void DiscoverView(ImDrawList* dl, const Fonts& f, Layout& l) {
  PageTop(dl, f, l);
  const Charts& top = catalog::GetTop();
  const std::string where = "Most played in " + catalog::CountryName() + " on Apple Music";
  if (SectionTitle(dl, f, l, "Top songs", top.songsState == Load::Ready && !top.songs.empty() ? "Play all" : nullptr, false, where.c_str()))
    g.app->player.Play(top.songs, 0);
  if (top.songsState == Load::Failed) {
    if (ErrorBlock(dl, f, l, "The charts didn't load.")) catalog::RetryTop();
  } else if (top.songsState != Load::Ready) {
    Skeleton(dl, l, 6);
  } else {
    const std::vector<Song> songs = top.songs;
    SongTable(dl, f, l, "topsongs", songs, {.limit = g.topExpanded ? (size_t)25 : (size_t)10});
    if (songs.size() > 10) {
      l.y += S(12);
      if (Pill(dl, "##topmore", f.label, {l.x, l.y}, g.topExpanded ? "Show less" : "Show all 25", PillKind::Outline)) g.topExpanded = !g.topExpanded;
      l.y += PillHeight();
    }
  }
  l.y += S(44);

  SectionTitle(dl, f, l, "Top albums", nullptr, false, where.c_str());
  if (top.albumsState == Load::Failed) {
    if (ErrorBlock(dl, f, l, "The album chart didn't load.")) catalog::RetryTop();
  } else if (top.albumsState != Load::Ready) {
    Skeleton(dl, l, 3);
  } else {
    const std::vector<Album> albums = top.albums;
    AlbumGrid(dl, f, l, "topalbums", albums);
  }
}

void TopResult(ImDrawList* dl, const Fonts& f, Layout& l, const std::vector<Song>& songs) {
  const Song& s = songs.front();
  const float h = S(132), pad = S(22), art = h - 2 * pad;
  const ImVec2 a{l.x, l.y}, b{l.x + l.w, l.y + h};
  const Hit card = HitArea("##topresult", a, b - a, true);
  dl->AddRectFilled(a, b, draw::Mix(theme::kSurface, theme::kSurface2, card.hover), S(tk::radius::kLg));
  dl->AddRect(a, b, col::kLineSubtle, S(tk::radius::kLg), 0, S(1));
  Art(dl, s.artwork, s.albumId, a + ImVec2(pad, pad), art, S(tk::radius::kSm));
  const float tx = a.x + pad + art + S(22);
  const bool current = IsCurrent(s.id) && Playing();
  const char* playLabel = current ? "Pause" : "Play";
  const float playW = PillWidth(f.label, playLabel, true);
  const float tw = b.x - tx - playW - S(40);
  dl->AddText(f.caption, Fs(f.caption), {tx, a.y + pad + S(2)}, Ink(ink::kSecondary), "Top result");
  Heading(dl, f.title, tk::type::kTitle, {tx, a.y + pad + S(22)}, Ink(1), s.title.c_str(), tw);
  if (LinkText(dl, "##topartist", f.body, Fs(f.body), {tx, a.y + pad + S(52)}, s.artist, tw, ink::kSecondary) && s.artistId) Go({View::Artist, s.artistId});
  if (LinkText(dl, "##topalbum", f.meta, Fs(f.meta), {tx, a.y + pad + S(72)}, AlbumTitle(s.album), tw, ink::kTertiary) && s.albumId) Go({View::Album, s.albumId});
  if (Pill(dl, "##topplay", f.label, {b.x - pad - playW, a.y + (h - PillHeight()) / 2}, playLabel, PillKind::Primary, true, current ? Icon::Pause : Icon::Play))
    PlayFrom(songs, 0);
  if (card.rightClicked) OpenSongMenu(s);
  l.y += h + S(36);
}

void SearchView(ImDrawList* dl, const Fonts& f, Layout& l) {
  PageTop(dl, f, l);
  const SearchPage& r = catalog::GetSearch();
  std::string q = g.query;
  while (!q.empty() && q.back() == ' ') q.pop_back();
  if (q.size() < 2) {
    PageTitle(dl, f, l, "Search", nullptr);
    EmptyState(dl, f, l, Icon::Search, "Find any song", "Search songs, albums and artists from the Apple Music catalog.");
    return;
  }
  const std::string sub = "Results for \xE2\x80\x9C" + q + "\xE2\x80\x9D";
  PageTitle(dl, f, l, "Search", sub.c_str());
  if (r.state == Load::Failed) {
    if (ErrorBlock(dl, f, l, "Search didn't go through.")) catalog::RetrySearch();
    return;
  }
  const bool empty = r.songs.empty() && r.albums.empty() && r.artists.empty();
  if (empty && (r.state == Load::Loading || g.queryEditedAt >= 0)) { Skeleton(dl, l, 6); return; }
  if (empty) {
    EmptyState(dl, f, l, Icon::Search, "No results", "Try another spelling, or search for the artist.");
    return;
  }
  const std::vector<Song> songs = r.songs;
  if (!songs.empty()) {
    TopResult(dl, f, l, songs);
    const bool more = songs.size() > 6;
    if (SectionTitle(dl, f, l, "Songs", more ? (g.searchExpanded ? "Show less" : "Show all") : nullptr)) g.searchExpanded = !g.searchExpanded;
    SongTable(dl, f, l, "searchsongs", songs, {.limit = g.searchExpanded ? (size_t)25 : (size_t)6});
    l.y += S(36);
  }
  if (!r.artists.empty()) {
    SectionTitle(dl, f, l, "Artists");
    const std::vector<ArtistRef> artists = r.artists;
    ArtistChips(dl, f, l, artists);
  }
  if (!r.albums.empty()) {
    SectionTitle(dl, f, l, "Albums");
    const std::vector<Album> albums = r.albums;
    AlbumGrid(dl, f, l, "searchalbums", albums);
  }
}

void AlbumView(ImDrawList* dl, const Fonts& f, Layout& l, int64_t id) {
  PageTop(dl, f, l);
  const AlbumPage& page = catalog::GetAlbum(id);
  if (page.state == Load::Failed) {
    if (ErrorBlock(dl, f, l, "This album didn't load.")) catalog::RetryAlbum(id);
    return;
  }
  if (page.state != Load::Ready) { Skeleton(dl, l, 8); return; }
  const Album a = page.album;
  const std::vector<Song> songs = page.songs;

  const float art = std::min(S(tk::size::kArtLg), l.w * 0.34f);
  Art(dl, a.artwork, a.id, {l.x, l.y}, art, S(tk::radius::kLg));
  const float tx = l.x + art + S(32), tw = l.x + l.w - tx;
  const char* kind;
  const std::string title = AlbumTitle(a.title, &kind);
  const float block = Fs(f.caption) + S(10) + Fs(f.hero) + S(10) + Fs(f.bodyStrong) + S(8) + Fs(f.meta) + S(24) + PillHeight();
  float y = l.y + std::max(0.0f, art - block);
  dl->AddText(f.caption, Fs(f.caption), {tx, y}, Ink(ink::kSecondary), kind);
  y += Fs(f.caption) + S(10);
  Heading(dl, f.hero, tk::type::kHero, {tx, y}, Ink(1), title.c_str(), tw);
  y += Fs(f.hero) + S(10);
  if (LinkText(dl, "##albumartist", f.bodyStrong, Fs(f.bodyStrong), {tx, y}, a.artist, tw, 1.0f) && a.artistId) Go({View::Artist, a.artistId});
  y += Fs(f.bodyStrong) + S(8);
  int totalMs = 0;
  for (const Song& s : songs) totalMs += s.durationMs;
  const int minutes = (totalMs + 30000) / 60000;
  std::string meta = a.genre;
  if (!a.releaseDate.empty()) meta += (meta.empty() ? "" : kDot) + Year(a.releaseDate);
  meta += (meta.empty() ? "" : kDot) + Count(songs.size(), "song", "songs") + ", " + std::to_string(minutes) + " min";
  dl->AddText(f.meta, Fs(f.meta), {tx, y}, Ink(ink::kSecondary), meta.c_str());
  if (a.explicit_) ExplicitBadge(dl, f, {tx + draw::TextWidth(f.meta, Fs(f.meta), meta.c_str()) + S(8), y + S(1)}, S(13));
  y += Fs(f.meta) + S(24);
  const bool current = Playing() && g.app->player.Current() && g.app->player.Current()->albumId == a.id;
  const char* playLabel = current ? "Pause" : "Play";
  if (Pill(dl, "##albumplay", f.label, {tx, y}, playLabel, PillKind::Primary, true, current ? Icon::Pause : Icon::Play)) {
    if (current) g.app->player.Toggle();
    else if (!songs.empty()) g.app->player.Play(songs, 0);
  }
  const float sx = tx + PillWidth(f.label, playLabel, true) + S(10);
  if (Pill(dl, "##albumshuffle", f.label, {sx, y}, "Shuffle", PillKind::Outline, true, Icon::Shuffle) && !songs.empty())
    g.app->player.Play(songs, rand() % (int)songs.size(), true);
  if (!a.viewUrl.empty()) {
    const float lx = sx + PillWidth(f.label, "Shuffle", true) + S(18);
    if (lx + S(120) < l.x + l.w && LinkText(dl, "##albumlink", f.meta, Fs(f.meta), {lx, y + (PillHeight() - Fs(f.meta)) / 2}, "Apple Music \xE2\x86\x97", S(120), ink::kSecondary))
      OpenUrl(a.viewUrl);
  }
  l.y += art + S(40);

  SongTable(dl, f, l, "albumsongs", songs, {.art = false, .album = false, .trackNumbers = true});

  l.y += S(20);
  dl->AddText(f.meta, Fs(f.meta), {l.x, l.y}, Ink(ink::kSecondary), LongDate(a.releaseDate).c_str());
  l.y += Fs(f.meta) + S(4);
  if (!a.copyright.empty()) {
    draw::TextEllipsis(dl, f.micro, Fs(f.micro), {l.x, l.y}, Ink(ink::kTertiary), a.copyright.c_str(), l.w);
    l.y += Fs(f.micro) + S(4);
  }
}

void ArtistView(ImDrawList* dl, const Fonts& f, Layout& l, int64_t id) {
  PageTop(dl, f, l);
  const ArtistPage& page = catalog::GetArtist(id);
  if (page.state == Load::Failed) {
    if (ErrorBlock(dl, f, l, "This artist didn't load.")) catalog::RetryArtist(id);
    return;
  }
  if (page.state != Load::Ready) { Skeleton(dl, l, 6); return; }
  const ArtistPage p = page;

  // A wide banner from their releases; no artist-photo API is required.
  const float bannerH = S(210);
  const float r = S(tk::radius::kLg);
  const ImVec2 bannerMin{l.x, l.y}, bannerMax{l.x + l.w, l.y + bannerH};
  dl->AddRectFilled(bannerMin, bannerMax, theme::kSurface2, r);
  const int covers = std::min(4, (int)p.albums.size());
  for (int i = 0; i < covers; ++i) {
    const float tileW = l.w / covers;
    const float side = std::max(tileW, bannerH);
    float fade = 0;
    if (const ImTextureID texture = artwork::Get(p.albums[i].artwork, side, &fade)) {
      const ImVec2 uv{(1 - tileW / side) / 2, (1 - bannerH / side) / 2};
      const ImDrawFlags corners = (i == 0 ? ImDrawFlags_RoundCornersLeft : 0) | (i == covers - 1 ? ImDrawFlags_RoundCornersRight : 0);
      dl->AddImageRounded(texture, {l.x + i * tileW, l.y}, {l.x + (i + 1) * tileW, l.y + bannerH}, uv, {1 - uv.x, 1 - uv.y}, Ink(fade),
                          corners ? r : 0.0f, corners ? corners : ImDrawFlags_RoundCornersNone);
    }
  }
  FadeUp(dl, bannerMin, bannerMax, r, theme::kBg, bannerMin.y - bannerH * 0.4f);
  l.y += bannerH - S(36);

  // Keep the monogram and identity legible over the banner's dark lower edge.
  const float rad = S(62);
  const ImVec2 c{l.x + rad, l.y + rad};
  dl->AddCircleFilled(c, rad, theme::kSurface2, 64);
  dl->AddCircle(c, rad, col::kLine, 64, S(1));
  const char initial[2] = {p.artist.name.empty() ? '?' : (char)toupper((unsigned char)p.artist.name[0]), 0};
  const float iw = draw::TextWidth(f.hero, Fs(f.hero), initial);
  dl->AddText(f.hero, Fs(f.hero), c - ImVec2(iw / 2, Fs(f.hero) / 2), Ink(0.85f), initial);

  const float tx = l.x + 2 * rad + S(30), tw = l.x + l.w - tx;
  float y = l.y + S(6);
  dl->AddText(f.caption, Fs(f.caption), {tx, y}, Ink(ink::kSecondary), "Artist");
  y += Fs(f.caption) + S(10);
  Heading(dl, f.hero, tk::type::kHero, {tx, y}, Ink(1), p.artist.name.c_str(), tw);
  y += Fs(f.hero) + S(6);
  if (!p.artist.genre.empty()) dl->AddText(f.meta, Fs(f.meta), {tx, y}, Ink(ink::kSecondary), p.artist.genre.c_str());
  y += Fs(f.meta) + S(16);
  if (!p.songs.empty() && Pill(dl, "##artistplay", f.label, {tx, y}, "Play", PillKind::Primary, true, Icon::Play)) g.app->player.Play(p.songs, 0);
  if (!p.viewUrl.empty()) {
    const float lx = tx + (p.songs.empty() ? 0 : PillWidth(f.label, "Play", true) + S(18));
    if (LinkText(dl, "##artistlink", f.meta, Fs(f.meta), {lx, y + (PillHeight() - Fs(f.meta)) / 2}, "Apple Music \xE2\x86\x97", S(120), ink::kSecondary))
      OpenUrl(p.viewUrl);
  }
  l.y += 2 * rad + S(44);

  if (!p.songs.empty()) {
    SectionTitle(dl, f, l, "Top songs");
    SongTable(dl, f, l, "artistsongs", p.songs, {});
    l.y += S(36);
  }
  std::vector<Album> albums, singles;
  for (const Album& a : p.albums) {
    const char* kind;
    AlbumTitle(a.title, &kind);
    (strcmp(kind, "Album") == 0 ? albums : singles).push_back(a);
  }
  if (!albums.empty()) {
    SectionTitle(dl, f, l, "Albums");
    AlbumGrid(dl, f, l, "artistalbums", albums);
  }
  if (!singles.empty()) {
    SectionTitle(dl, f, l, "Singles & EPs");
    AlbumGrid(dl, f, l, "artistsingles", singles);
  }
}

void ArtistsView(ImDrawList* dl, const Fonts& f, Layout& l) {
  PageTop(dl, f, l);
  const std::vector<LibraryArtist> artists = LibraryArtists();
  SectionTitle(dl, f, l, "Your artists", nullptr, false, artists.empty() ? nullptr : "From the songs you've played and liked");
  if (artists.empty()) {
    EmptyState(dl, f, l, Icon::Artists, "No artists yet", "Artists you listen to show up here.");
    return;
  }
  ArtistGrid(dl, f, l, artists);
}

void LibraryView(ImDrawList* dl, const Fonts& f, Layout& l, float scrollOriginY) {
  PageTop(dl, f, l);
  SectionTitle(dl, f, l, "Your library");
  LibraryCards(dl, f, l);

  const std::vector<Album> albums = library::RecentAlbums();
  if (g.scrollToAlbums) {
    g.scrollToAlbums = false;
    if (!albums.empty()) ImGui::SetScrollY(std::max(0.0f, l.y - scrollOriginY - S(12)));
  }
  if (!albums.empty()) {
    SectionTitle(dl, f, l, "Recently played albums");
    AlbumGrid(dl, f, l, "libraryalbums", albums);
  }
  const std::vector<Song> liked = library::Liked();
  if (SectionTitle(dl, f, l, "Liked songs", liked.size() > 5 ? "See all" : nullptr)) Go({View::Liked});
  if (liked.empty()) {
    EmptyState(dl, f, l, Icon::Heart, "No liked songs yet", "Tap the heart on any song to keep it here.");
    return;
  }
  SongTable(dl, f, l, "libraryliked", liked, {.limit = 5});
}

// `clearable` offers "Clear" beside Play and Shuffle (Recently played).
void CollectionView(ImDrawList* dl, const Fonts& f, Layout& l, const char* title, const std::vector<Song>& songs,
                    Icon emptyIcon, const char* emptyTitle, const char* emptyBody, bool clearable = false) {
  PageTop(dl, f, l);
  const std::string sub = Count(songs.size(), "song", "songs");
  PageTitle(dl, f, l, title, songs.empty() ? nullptr : sub.c_str());
  if (songs.empty()) {
    EmptyState(dl, f, l, emptyIcon, emptyTitle, emptyBody);
    return;
  }
  if (Pill(dl, "##collectionplay", f.label, {l.x, l.y}, "Play", PillKind::Primary, true, Icon::Play)) g.app->player.Play(songs, 0);
  const float shuffleX = l.x + PillWidth(f.label, "Play", true) + S(10);
  if (Pill(dl, "##collectionshuffle", f.label, {shuffleX, l.y}, "Shuffle", PillKind::Outline, true, Icon::Shuffle))
    g.app->player.Play(songs, rand() % (int)songs.size(), true);
  if (clearable && Pill(dl, "##collectionclear", f.label, {shuffleX + PillWidth(f.label, "Shuffle", true) + S(10), l.y}, "Clear", PillKind::Outline))
    g.openClearRecent = true;
  l.y += PillHeight() + S(28);
  SongTable(dl, f, l, title, songs, {});
}

void RecentView(ImDrawList* dl, const Fonts& f, Layout& l) {
  const std::vector<Song> recent = library::Recent();
  const std::vector<Album> albums = library::RecentAlbums();
  if (recent.empty() && !albums.empty()) {
    // Every song was removed one by one; the albums are still worth showing, and clearing.
    PageTop(dl, f, l);
    PageTitle(dl, f, l, "Recently played", nullptr);
    if (Pill(dl, "##albumsclear", f.label, {l.x, l.y}, "Clear", PillKind::Outline)) g.openClearRecent = true;
    l.y += PillHeight();
  } else {
    CollectionView(dl, f, l, "Recently played", recent, Icon::History, "Nothing played yet", "Songs you listen to show up here.", true);
  }
  if (albums.empty()) return;
  l.y += S(36);
  SectionTitle(dl, f, l, "Recently played albums");
  AlbumGrid(dl, f, l, "recentalbums", albums);
}

void MainContent(const Fonts& f, ImVec2 min, ImVec2 max, float rightPad) {
  ImGui::SetCursorScreenPos(min);
  ImGui::BeginChild("##main", max - min, ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
  if (g.scrollTop) { ImGui::SetScrollY(0); g.scrollTop = false; }
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float pad = S(tk::layout::kGutter);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  Layout l{origin.x + pad, origin.y + S(20), ImGui::GetContentRegionAvail().x - pad - rightPad};

  switch (g.route.view) {
    case View::Home: HomeView(dl, f, l); break;
    case View::Discover: DiscoverView(dl, f, l); break;
    case View::Search: SearchView(dl, f, l); break;
    case View::Album: AlbumView(dl, f, l, g.route.id); break;
    case View::Artist: ArtistView(dl, f, l, g.route.id); break;
    case View::Artists: ArtistsView(dl, f, l); break;
    case View::Library: LibraryView(dl, f, l, origin.y); break;
    case View::Liked: {
      const std::vector<Song> liked = library::Liked();
      CollectionView(dl, f, l, "Liked songs", liked, Icon::Heart, "No liked songs yet", "Tap the heart on any song to keep it here.");
      break;
    }
    case View::Recent: RecentView(dl, f, l); break;
  }

  ImGui::SetCursorScreenPos({origin.x, l.y});
  ImGui::Dummy({1, S(32)});
  ImGui::EndChild();
}

// --- Now-playing panel -------------------------------------------------------------------------
// The reference's right-hand card: the cover, the song, progress, the transport and Up next.

void NowPanel(ImDrawList* dl, const Fonts& f, ImVec2 a, ImVec2 b) {
  const float r = S(tk::radius::kXl);
  dl->AddRectFilled(a, b, theme::kSurface, r);
  dl->AddRect(a, b, col::kLineSubtle, r, 0, S(1));
  const float pad = S(24);
  const float x = a.x + pad, w = b.x - a.x - 2 * pad;
  float y = a.y + pad;
  const Song* current = g.app->player.Current();
  const Song s = current ? *current : Song{};
  const bool has = current != nullptr;

  // The cover takes what the details, the controls and one Up next row leave.
  const float art = std::floor(std::clamp(b.y - a.y - 2 * pad - S(306), S(96), w));
  const ImVec2 ap{a.x + std::floor((b.x - a.x - art) / 2), y};
  if (has) {
    const Hit cover = HitArea("##panelcover", ap, {art, art});
    Art(dl, s.artwork, s.albumId, ap, art, S(tk::radius::kLg));
    if (cover.hover > 0.01f) {
      dl->AddRectFilled(ap, ap + ImVec2(art, art), draw::WithAlpha(col::kScrim, cover.hover * 0.7f), S(tk::radius::kLg));
      draw::DrawIcon(dl, Icon::Expand, ap + ImVec2(art, art) * 0.5f, S(28), Ink(cover.hover));
    }
    if (cover.pressed) OpenFull(false);
    if (cover.hovered) ImGui::SetTooltip("Full player");
  } else {
    draw::Cover(dl, ap, art, 0, S(tk::radius::kLg), -1);
  }
  y += art + S(20);

  // Song and artist, with the like button.
  const float textW = w - S(36);
  if (has) {
    const float titleRoom = textW - (s.explicit_ ? S(22) : 0);
    const float titleW = std::min(draw::TextWidth(f.title, Fs(f.title), s.title.c_str()), titleRoom);
    if (LinkText(dl, "##paneltitle", f.title, Fs(f.title), {x, y}, s.title, titleRoom, 1.0f) && s.albumId) Go({View::Album, s.albumId});
    if (s.explicit_) ExplicitBadge(dl, f, {x + titleW + S(7), y + S(4)}, S(14));
    if (LinkText(dl, "##panelartist", f.body, Fs(f.body), {x, y + Fs(f.title) + S(6)}, s.artist, textW, ink::kSecondary) && s.artistId) Go({View::Artist, s.artistId});
    if (LikeButton(dl, "##panellike", library::IsLiked(s.id), {x + w - S(12), y + Fs(f.title) / 2 + S(2)}, S(32), S(19))) library::ToggleLike(s);
  } else {
    dl->AddText(f.title, Fs(f.title), {x, y}, Ink(1), "Not playing");
    dl->AddText(f.body, Fs(f.body), {x, y + Fs(f.title) + S(6)}, Ink(ink::kSecondary), "Pick a song to start.");
  }
  y += Fs(f.title) + S(6) + Fs(f.body) + S(22);

  // Progress and time.
  const float fraction = ProgressSlider(dl, "##panelprogress", {x, y}, w, S(3), has);
  y += S(12);
  const double duration = std::max(1.0, g.app->player.Duration());
  const std::string elapsed = has ? Clock(fraction * duration) : "0:00", total = has ? Clock(duration) : "0:00";
  dl->AddText(f.micro, Fs(f.micro), {x, y}, Ink(ink::kSecondary), elapsed.c_str());
  dl->AddText(f.micro, Fs(f.micro), {x + w - draw::TextWidth(f.micro, Fs(f.micro), total.c_str()), y}, Ink(ink::kSecondary), total.c_str());
  y += Fs(f.micro) + S(14);

  // Shuffle, previous, play, next, repeat across the full width.
  const float cy = y + S(22);
  if (IconButton(dl, "##panelshuffle", Icon::Shuffle, {x + S(10), cy}, S(36), S(19), ink::kSecondary, g.app->player.Shuffle(), has)) g.app->player.ToggleShuffle();
  if (IconButton(dl, "##panelprev", Icon::Previous, {x + w * 0.27f, cy}, S(38), S(21), 1.0f, false, has)) g.app->player.Previous();
  if (PlayDisc(dl, "##panelplay", {x + w / 2, cy}, S(tk::size::kControl) + S(4), Playing(), has)) g.app->player.Toggle();
  if (IconButton(dl, "##panelnext", Icon::Next, {x + w * 0.73f, cy}, S(38), S(21), 1.0f, false, has)) g.app->player.Next();
  if (IconButton(dl, "##panelrepeat", g.app->player.Repeat() == Player::RepeatMode::One ? Icon::RepeatOne : Icon::Repeat, {x + w - S(10), cy}, S(36), S(19), ink::kSecondary, g.app->player.Repeat() != Player::RepeatMode::Off, has))
    g.app->player.CycleRepeat();
  y = cy + S(22) + S(24);

  // Up next.
  dl->AddText(f.caption, Fs(f.caption), {x, y}, Ink(1), "Up next");
  if (IconButton(dl, "##panelqueue", Icon::Sliders, {x + w - S(10), y + Fs(f.caption) / 2}, S(30), S(18), ink::kSecondary, g.queueOpen)) ToggleQueue();
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Edit the queue");
  y += Fs(f.caption) + S(12);
  const auto upcoming = g.app->player.Queue();
  if (upcoming.empty()) {
    dl->AddText(f.meta, Fs(f.meta), {x, y + S(4)}, Ink(ink::kTertiary), has ? "Nothing queued after this song." : "Nothing queued.");
    return;
  }
  const float rowH = S(56), artS = S(tk::size::kArtXs);
  uint64_t playId = 0;
  for (size_t i = 0; i < upcoming.size() && y + rowH <= b.y - pad + S(8); ++i) {
    const Song& q = upcoming[i].song;
    ImGui::PushID(std::to_string(upcoming[i].id).c_str());
    const ImVec2 ra{x - S(8), y}, rb{x + w + S(8), y + rowH - S(4)};
    const Hit hit = HitArea("##panelrow", ra, rb - ra);
    if (hit.hover > 0.001f) dl->AddRectFilled(ra, rb, Ink(ink::kHover * hit.hover), S(tk::radius::kMd));
    Art(dl, q.artwork, q.albumId, {x, y + (rowH - S(4) - artS) / 2}, artS, S(tk::radius::kXs));
    const float tx = x + artS + S(14), tw = x + w - tx;
    draw::TextEllipsis(dl, f.label, Fs(f.label), {tx, y + S(8)}, Ink(1), q.title.c_str(), tw);
    draw::TextEllipsis(dl, f.caption, Fs(f.caption), {tx, y + S(28)}, Ink(ink::kSecondary), q.artist.c_str(), tw);
    if (hit.pressed) playId = upcoming[i].id;
    if (hit.rightClicked) OpenSongMenu(q);
    ImGui::PopID();
    y += rowH;
  }
  if (playId) g.app->player.PlayQueued(playId);
}

// --- Drawers: lyrics and the editable queue ----------------------------------------------------

void KaraokeLyrics(const Fonts& f, const LyricsPage& lyrics, float width, bool motion) {
  const double now = g.app->player.DisplayTime();
  const int active = catalog::ActiveLyricLine(lyrics.lines, now);
  const float viewport = ImGui::GetWindowHeight();
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float textWidth = std::max(S(1), width - S(36));
  const float size = Fs(f.title);
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  if (ImGui::IsWindowHovered() && (ImGui::GetIO().MouseWheel != 0 ||
      (ImGui::IsMouseDown(ImGuiMouseButton_Left) && mouse.x > ImGui::GetWindowPos().x + width)))
    g.lyricsFollow = false;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  float y = viewport * 0.3f, target = 0;
  for (int i = 0; i < (int)lyrics.lines.size(); ++i) {
    const LyricLine& line = lyrics.lines[i];
    const char* text = line.text.empty() ? "\xE2\x80\xA2 \xE2\x80\xA2 \xE2\x80\xA2" : line.text.c_str();
    const ImVec2 measured = f.title->CalcTextSizeA(size, FLT_MAX, textWidth, text);
    const float height = measured.y + S(32);
    const ImVec2 pos{origin.x, origin.y + y};
    const bool current = i == active;
    if (current) target = y + height / 2 - viewport * 0.38f;
    if (ImGui::IsRectVisible(pos, {pos.x + width, pos.y + height})) {
      ImGui::PushID(i);
      ImGui::SetCursorScreenPos(pos);
      if (ImGui::InvisibleButton("##lyricline", {width, height}, ImGuiButtonFlags_EnableNav) && g.app->player.Loaded()) {
        g.app->player.Seek(line.time);
        g.lyricsFollow = true;
      }
      const bool hovered = ImGui::IsItemHovered();
      if (hovered && g.app->player.Loaded()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
      if (current || hovered) {
        dl->AddRectFilled(pos, pos + ImVec2(width, height - S(6)), Ink(current ? ink::kPress : ink::kHover), S(tk::radius::kMd));
        if (current) dl->AddRectFilled(pos + ImVec2(S(4), S(17)), pos + ImVec2(S(6), height - S(23)), Ink(0.8f), S(1));
      }
      const ImVec2 textPos = pos + ImVec2(S(18), S(13));
      const int first = dl->VtxBuffer.Size;
      dl->AddText(f.title, size, textPos, Ink(current ? 1.0f : hovered ? 0.75f : ink::kTertiary), text, nullptr, textWidth);
      if (current && motion && !line.text.empty()) {
        // LRCLIB gives line timestamps, so the within-line sweep is interpolated, not word timing.
        const double end = i + 1 < (int)lyrics.lines.size() ? lyrics.lines[i + 1].time
            : std::max(line.time + 1.0, std::min(g.app->player.Duration(), line.time + 8.0));
        const float progress = (float)std::clamp((now - line.time) / std::max(0.1, end - line.time), 0.0, 1.0);
        const float rows = std::max(1.0f, std::round(measured.y / size));
        for (int v = first; v < dl->VtxBuffer.Size; ++v) {
          ImDrawVert& vertex = dl->VtxBuffer[v];
          const float row = std::clamp(std::floor((vertex.pos.y - textPos.y) / size), 0.0f, rows - 1);
          const float span = rows == 1 ? std::max(1.0f, measured.x) : textWidth;
          const float along = (row + std::clamp((vertex.pos.x - textPos.x) / span, 0.0f, 1.0f)) / rows;
          const float lit = std::clamp((progress - along) * 14.0f + 0.5f, 0.0f, 1.0f);
          vertex.col = Ink(0.55f + 0.45f * lit);
        }
      }
      ImGui::PopID();
    }
    y += height;
  }
  ImGui::SetCursorScreenPos({origin.x, origin.y + y});
  ImGui::Dummy({width, viewport * 0.5f});
  if (g.lyricsFollow) {
    target = std::clamp(target, 0.0f, std::max(0.0f, y - viewport * 0.5f));
    const float scroll = ImGui::GetScrollY();
    const bool snap = !motion || std::fabs(now - g.lyricsLastTime) > 1.5;
    const float next = snap ? target : scroll + (target - scroll) * (1 - std::exp(-9.0f * ImGui::GetIO().DeltaTime));
    ImGui::SetScrollY(std::fabs(target - next) < S(0.5f) ? target : next);
    if (motion && std::fabs(target - next) >= S(0.5f)) g.animating = true;
  }
  g.lyricsLastTime = now;
}

// The card both drawers sit on: the panel's surface, its radius and hairline, slid in by `open`.
void DrawerCard(ImDrawList* dl, ImVec2 a, ImVec2 b) {
  const float r = S(tk::radius::kXl);
  dl->AddRectFilled(a + ImVec2(0, S(10)), b + ImVec2(0, S(14)), IM_COL32(0, 0, 0, 90), r + S(6));
  dl->AddRectFilled(a, b, theme::kSurface, r);
  dl->AddRect(a, b, col::kLineSubtle, r, 0, S(1));
}

void FadeChild(ImDrawList* dl, int firstVertex, float alpha) {
  if (alpha >= 0.999f) return;
  for (int i = firstVertex; i < dl->VtxBuffer.Size; ++i) dl->VtxBuffer[i].col = draw::WithAlpha(dl->VtxBuffer[i].col, alpha);
}

void LyricsDrawer(const Fonts& f, ImVec2 min, ImVec2 max) {
  const float open = Anim(ImGui::GetID("##lyricsopen"), g.lyricsOpen ? 1.0f : 0.0f, 16.0f);
  if (open < 0.01f) return;
  const ImVec2 shift{S(24) * (1 - open), 0};
  const ImVec2 a = min + shift, b = max + shift;
  ImGui::SetCursorScreenPos(a);
  ImGui::BeginChild("##lyrics", b - a, ImGuiChildFlags_None,
                    ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoScrollbar);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const int firstVertex = dl->VtxBuffer.Size;
  const Song* song = g.app->player.Current();
  DrawerCard(dl, a, b);
  if (song) {
    float fade = 0;
    if (const ImTextureID art = artwork::Get(song->artwork, S(64), &fade)) {
      // Magnify a small patch into a diffused album-colour wash under the text.
      dl->AddImageRounded(art, a, b, {0.46f, 0.46f}, {0.54f, 0.54f}, Ink(0.12f * fade), S(tk::radius::kXl));
    }
  }
  const float x = a.x + S(24), width = b.x - a.x - S(48);
  Heading(dl, f.title, tk::type::kTitle, {x, a.y + S(24)}, Ink(1), "Lyrics");
  if (IconButton(dl, "##lyricsclose", Icon::WinClose, {b.x - S(30), a.y + S(36)}, S(30), S(10), ink::kSecondary))
    g.lyricsOpen = false;
  if (song) {
    draw::TextEllipsis(dl, f.label, Fs(f.label), {x, a.y + S(58)}, Ink(1), song->title.c_str(), width);
    draw::TextEllipsis(dl, f.meta, Fs(f.meta), {x, a.y + S(80)}, Ink(ink::kSecondary), song->artist.c_str(), width);
  }
  ImGui::SetCursorScreenPos({x, a.y + S(112)});
  ImGui::BeginChild("##lyricstext", {width, std::max(S(1), b.y - a.y - S(162))});
  const int64_t id = song ? song->id : 0;
  if (g.lyricsSongId != id) {
    ImGui::SetScrollY(0);
    g.lyricsSongId = id;
    g.lyricsFollow = true;
    g.lyricsLastTime = -100;
  }
  bool synced = false;
  ImGui::PushFont(f.body);
  ImGui::PushTextWrapPos(0);
  if (!song) ImGui::TextUnformatted("Play a song to see its lyrics.");
  else {
    const LyricsPage& lyrics = catalog::GetLyrics(*song);
    if (lyrics.state == Load::Loading) ImGui::TextUnformatted("Finding lyrics...");
    else if (lyrics.state == Load::Failed) {
      ImGui::TextUnformatted("Lyrics couldn't load. Check your connection and try again.");
      ImGui::Spacing();
      if (ImGui::Button("Retry", {S(80), S(32)})) catalog::RetryLyrics(*song);
    } else if (lyrics.instrumental) ImGui::TextUnformatted("Instrumental \xE2\x80\x94 no lyrics.");
    else if (!lyrics.lines.empty()) {
      synced = true;
      KaraokeLyrics(f, lyrics, std::max(S(1), ImGui::GetContentRegionAvail().x), Motion());
    }
    else if (lyrics.text.empty()) ImGui::TextUnformatted("Lyrics aren't available for this song yet.");
    else {
      ImGui::TextDisabled("Timed lyrics unavailable");
      ImGui::Dummy({1, S(16)});
      ImGui::TextUnformatted(lyrics.text.c_str());
    }
  }
  ImGui::PopTextWrapPos();
  ImGui::PopFont();
  ImGui::EndChild();
  if (LinkText(dl, "##lyricssource", f.micro, Fs(f.micro), {x, b.y - S(30)}, "Lyrics by LRCLIB", S(120), ink::kSecondary))
    OpenUrl("https://lrclib.net");
  if (synced && LinkText(dl, "##lyricsfollow", f.micro, Fs(f.micro), {b.x - S(128), b.y - S(30)},
                        g.lyricsFollow ? "Following lyrics" : "Resume live lyrics", S(110), g.lyricsFollow ? ink::kSecondary : 1.0f))
    g.lyricsFollow = !g.lyricsFollow;
  FadeChild(dl, firstVertex, open);
  ImGui::EndChild();
}

// Edits made while a snapshot of the queue is being drawn, applied once it has been, so a click
// never invalidates another row.
struct QueueEdit {
  uint64_t play = 0, remove = 0, move = 0, before = 0;
  void Apply() const {
    if (remove) g.app->player.RemoveQueued(remove);
    if (move) g.app->player.MoveQueued(move, before);
    if (play) g.app->player.PlayQueued(play);
  }
};

// Drag to reorder, for the queue row `a`..`b` whose hit area was just submitted.
void QueueDrag(ImDrawList* dl, const std::vector<Player::QueueItem>& queue, size_t index, ImVec2 a, ImVec2 b, QueueEdit& edit) {
  const Player::QueueItem& item = queue[index];
  if (ImGui::BeginDragDropSource()) {
    ImGui::SetDragDropPayload("SOM_QUEUE", &item.id, sizeof item.id);
    ImGui::TextUnformatted(item.song.title.c_str());
    ImGui::TextUnformatted(item.song.artist.c_str());
    ImGui::EndDragDropSource();
  }
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("SOM_QUEUE", ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
      const bool after = ImGui::GetIO().MousePos.y >= (a.y + b.y) / 2;
      const float lineY = after ? b.y : a.y;
      dl->AddLine({a.x, lineY}, {b.x, lineY}, Accent(0.9f), S(2));
      if (payload->IsDelivery() && payload->DataSize == sizeof(uint64_t)) {
        edit.move = *static_cast<const uint64_t*>(payload->Data);
        edit.before = !after ? item.id : index + 1 < queue.size() ? queue[index + 1].id : 0;
      }
    }
    ImGui::EndDragDropTarget();
  }
}

// A menu item drawn in som's style. Returns true when chosen.
bool MenuRow(ImDrawList* dl, const Fonts& f, const char* label, float w, bool enabled = true) {
  const float h = S(34);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const Hit hit = HitArea(label, p, {w, h});
  if (enabled && hit.hover > 0.001f) dl->AddRectFilled(p, p + ImVec2(w, h), draw::WithAlpha(theme::kSurface4, 0.7f * hit.hover), S(tk::radius::kMd) * 0.7f);
  dl->AddText(f.body, Fs(f.body), {p.x + S(12), p.y + (h - Fs(f.body)) / 2}, Ink(enabled ? 1.0f : ink::kTertiary), label);
  return enabled && hit.pressed;
}

void MenuDivider(ImDrawList* dl, float w) {
  const ImVec2 p = ImGui::GetCursorScreenPos();
  dl->AddLine({p.x + S(8), p.y + S(4)}, {p.x + w - S(8), p.y + S(4)}, col::kLineSubtle);
  ImGui::Dummy({w, S(9)});
}

// Begins the popup menu `id` in som's style; when true, finish with ImGui::EndPopup(). Escape closes it.
bool BeginMenuPopup(const char* id) {
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {S(6), S(6)});
  ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, S(tk::radius::kMd) + S(2));
  ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, S(1));
  const bool open = ImGui::BeginPopup(id);
  ImGui::PopStyleVar(3);
  if (open && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
  return open;
}

// The right-click menu of a queue row.
void QueueActions(const Fonts& f, const std::vector<Player::QueueItem>& queue, size_t index, bool open, QueueEdit& edit) {
  if (open) ImGui::OpenPopup("##queueactions");
  if (!BeginMenuPopup("##queueactions")) return;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const uint64_t id = queue[index].id;
  const bool first = index == 0, last = index + 1 >= queue.size();
  const float w = S(200);
  const auto item = [&](const char* label, bool enabled = true) {
    const bool chosen = MenuRow(dl, f, label, w, enabled);
    if (chosen) ImGui::CloseCurrentPopup();
    return chosen;
  };
  if (item("Play now")) edit.play = id;
  if (item("Move to next", !first)) { edit.move = id; edit.before = queue[0].id; }
  if (item("Move up", !first)) { edit.move = id; edit.before = queue[index - 1].id; }
  if (item("Move down", !last)) { edit.move = id; edit.before = index + 2 < queue.size() ? queue[index + 2].id : 0; }
  if (item("Remove from queue")) edit.remove = id;
  MenuDivider(dl, w);
  if (item("Song options...")) OpenSongMenu(queue[index].song);
  ImGui::EndPopup();
}

void QueueDrawer(const Fonts& f, ImVec2 min, ImVec2 max) {
  const float open = Anim(ImGui::GetID("##queueopen"), g.queueOpen ? 1.0f : 0.0f, 16.0f);
  if (open < 0.01f) return;
  const ImVec2 shift{S(24) * (1 - open), 0};
  const ImVec2 a = min + shift, b = max + shift;
  ImGui::SetCursorScreenPos(a);
  ImGui::BeginChild("##queue", b - a, ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const int firstVertex = dl->VtxBuffer.Size;
  // The card stays put while its rows scroll.
  dl->PushClipRect(a, b, false);
  DrawerCard(dl, a, b);
  dl->PopClipRect();
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float x = origin.x + S(22), cw = b.x - a.x - S(44);
  float y = origin.y + S(24);

  Heading(dl, f.title, tk::type::kTitle, {x, y}, Ink(1), "Up next");
  if (IconButton(dl, "##queueclose", Icon::WinClose, {x + cw - S(8), y + Fs(f.title) / 2}, S(30), S(10), ink::kSecondary)) g.queueOpen = false;
  y += Fs(f.title) + S(6);
  dl->AddText(f.meta, Fs(f.meta), {x, y}, Ink(ink::kSecondary), QueueMode());
  y += Fs(f.meta) + S(6);
  dl->AddText(f.meta, Fs(f.meta), {x, y}, Ink(ink::kTertiary), "Drag to reorder. Click \xC3\x97 to remove.");
  y += Fs(f.meta) + S(22);

  const auto upcoming = g.app->player.Queue();
  QueueEdit edit;
  auto row = [&](const Song& s, const char* id, bool current, int index = -1) {
    const ImVec2 ra{x - S(8), y}, rb{x + cw + S(8), y + S(54)};
    const Hit hit = HitArea(id, ra, {rb.x - ra.x - (current ? 0 : S(30)), rb.y - ra.y});
    if (!current) QueueDrag(dl, upcoming, index, ra, rb, edit);
    if (current || hit.hover > 0.001f) dl->AddRectFilled(ra, rb, Ink(current ? ink::kPress : ink::kHover * hit.hover), S(tk::radius::kMd));
    const float artX = x + (current ? 0 : S(14));
    if (!current) {
      for (int dot = 0; dot < 3; ++dot) {
        dl->AddCircleFilled({x - S(2), y + S(21.0f + dot * 6.0f)}, S(1), Ink(ink::kTertiary));
        dl->AddCircleFilled({x + S(3), y + S(21.0f + dot * 6.0f)}, S(1), Ink(ink::kTertiary));
      }
    }
    Art(dl, s.artwork, s.albumId, {artX, y + S(7)}, S(tk::size::kArtXs), S(tk::radius::kXs));
    const float tw = x + cw - S(38) - (artX + S(52));
    draw::TextEllipsis(dl, f.label, Fs(f.label), {artX + S(52), y + S(9)}, Ink(1), s.title.c_str(), tw);
    draw::TextEllipsis(dl, f.meta, Fs(f.meta), {artX + S(52), y + S(29)}, Ink(ink::kSecondary), s.artist.c_str(), tw);
    if (current && Playing()) draw::Waveform(dl, {x + cw - S(20), y + S(27)}, S(12), S(1.5f), S(1.5f), 4, Time(), true, Ink(0.85f));
    else if (current) {
      const std::string time = Clock(s.durationMs / 1000.0);
      const float tww = draw::TextWidth(f.meta, Fs(f.meta), time.c_str());
      dl->AddText(f.meta, Fs(f.meta), {x + cw - tww, y + (S(54) - Fs(f.meta)) / 2}, Ink(ink::kSecondary), time.c_str());
    }
    if (!current) {
      if (IconButton(dl, "##remove", Icon::WinClose, {x + cw - S(7), y + S(27)}, S(28), S(10), ink::kSecondary)) edit.remove = upcoming[index].id;
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("Remove from queue");
      QueueActions(f, upcoming, index, hit.rightClicked, edit);
    } else if (hit.rightClicked) OpenSongMenu(s);
    y += S(56);
    return hit.pressed;
  };

  if (const Song* current = g.app->player.Current()) {
    dl->AddText(f.caption, Fs(f.caption), {x, y}, Ink(ink::kSecondary), "Now playing");
    y += Fs(f.caption) + S(10);
    const Song copy = *current;
    row(copy, "##queuecurrent", true);
    y += S(14);
  }
  dl->AddText(f.caption, Fs(f.caption), {x, y}, Ink(ink::kSecondary), "Next");
  y += Fs(f.caption) + S(10);
  if (upcoming.empty()) {
    dl->AddText(f.meta, Fs(f.meta), {x, y}, Ink(ink::kTertiary), "Nothing queued. Right-click a song to add it.");
    y += S(30);
  }
  for (size_t i = 0; i < upcoming.size(); ++i) {
    ImGui::PushID(std::to_string(upcoming[i].id).c_str());
    if (row(upcoming[i].song, "##queuerow", false, (int)i)) edit.play = upcoming[i].id;
    ImGui::PopID();
  }
  edit.Apply();
  ImGui::SetCursorScreenPos({origin.x, y});
  ImGui::Dummy({1, S(20)});
  FadeChild(dl, firstVertex, open);
  ImGui::EndChild();
}

// --- Menus and Settings ------------------------------------------------------------------------

void SongMenu(const Fonts& f) {
  if (g.openMenu) { ImGui::OpenPopup("##songmenu"); g.openMenu = false; }
  if (BeginMenuPopup("##songmenu")) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const Song s = g.menuSong;
    const bool liked = library::IsLiked(s.id);
    const float w = S(232);
    auto done = [] { ImGui::CloseCurrentPopup(); };
    if (MenuRow(dl, f, "Play next", w)) { g.app->player.PlayNext(s); done(); }
    if (MenuRow(dl, f, "Add to queue", w)) { g.app->player.AddToQueue(s); done(); }
    MenuDivider(dl, w);
    if (MenuRow(dl, f, "Go to album", w, s.albumId != 0)) { Go({View::Album, s.albumId}); if (g.fullOpen) CloseFull(); done(); }
    if (MenuRow(dl, f, "Go to artist", w, s.artistId != 0)) { Go({View::Artist, s.artistId}); if (g.fullOpen) CloseFull(); done(); }
    MenuDivider(dl, w);
    if (MenuRow(dl, f, liked ? "Remove from Liked songs" : "Add to Liked songs", w)) { library::ToggleLike(s); done(); }
    if (library::IsRecent(s.id) && MenuRow(dl, f, "Remove from Recently Played", w)) { library::RemoveRecent(s.id); done(); }
    if (MenuRow(dl, f, "Open in Apple Music", w, !s.viewUrl.empty())) { OpenUrl(s.viewUrl); done(); }
    ImGui::EndPopup();
  }
}

void AlbumMenu(const Fonts& f) {
  if (g.openAlbumMenu) { ImGui::OpenPopup("##albummenu"); g.openAlbumMenu = false; }
  if (BeginMenuPopup("##albummenu")) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const int64_t id = g.menuAlbum.id, artistId = g.menuAlbum.artistId;
    const float w = S(232);
    const bool playing = Playing() && g.app->player.Current() && g.app->player.Current()->albumId == id;
    auto done = [] { ImGui::CloseCurrentPopup(); };
    if (MenuRow(dl, f, playing ? "Pause" : "Play", w)) { PlayAlbum(id); done(); }
    if (MenuRow(dl, f, "Go to artist", w, artistId != 0)) { Go({View::Artist, artistId}); done(); }
    if (library::IsRecentAlbum(id)) {
      MenuDivider(dl, w);
      if (MenuRow(dl, f, "Remove from Recently Played", w)) { library::RemoveRecentAlbum(id); done(); }
    }
    ImGui::EndPopup();
  }
}

void AccountMenu(const Fonts& f) {
  if (g.openAccount) {
    ImGui::OpenPopup("##accountmenu");
    g.openAccount = false;
  }
  ImGui::SetNextWindowPos(g.accountAnchor, ImGuiCond_Appearing, {1, 0});
  if (BeginMenuPopup("##accountmenu")) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float w = S(240);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    dl->AddText(f.micro, Fs(f.micro), {p.x + S(12), p.y + S(8)}, Ink(ink::kTertiary), "Signed in as");
    draw::TextEllipsis(dl, f.body, Fs(f.body), {p.x + S(12), p.y + S(26)}, Ink(1), g.app->settings.email.empty() ? "your som account" : g.app->settings.email.c_str(), w - S(24));
    ImGui::Dummy({w, S(52)});
    MenuDivider(dl, w);
    if (MenuRow(dl, f, "Settings", w)) { g.openSettings = true; ImGui::CloseCurrentPopup(); }
    if (MenuRow(dl, f, "Log out", w)) { ImGui::CloseCurrentPopup(); LogOut(); }
    ImGui::EndPopup();
  }
}

// A centred modal card. When it returns true, draw into it and finish with EndDialog; otherwise
// nothing was opened.
bool BeginDialog(const char* id, bool& open, ImVec2 size, float W, float H) {
  if (open) { ImGui::OpenPopup(id); open = false; }
  ImGui::SetNextWindowPos({W / 2, H / 2}, ImGuiCond_Always, {0.5f, 0.5f});
  ImGui::SetNextWindowSize(size);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(tk::radius::kXl));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, S(1));
  ImGui::PushStyleColor(ImGuiCol_PopupBg, ImGui::ColorConvertU32ToFloat4(theme::kSurface));
  const bool shown = ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar);
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(3);
  if (shown && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
  return shown;
}

bool DialogOpen() { return ImGui::IsPopupOpen("##settings") || ImGui::IsPopupOpen("##clearrecent"); }

// The accent choices: a swatch and its name each, a tick on the one in use.
void AccentPicker(ImDrawList* dl, const Fonts& f, ImVec2 pos, float width) {
  const int count = (int)std::size(theme::kAccents);
  const float step = width / count, r = S(14);
  for (int i = 0; i < count; ++i) {
    const theme::AccentChoice& choice = theme::kAccents[i];
    const bool on = theme::accent == &choice;
    const ImVec2 c{pos.x + step * (i + 0.5f), pos.y + r};
    ImGui::PushID(choice.id);
    const Hit h = HitArea("##accent", {c.x - step / 2, pos.y - S(4)}, {step, 2 * r + S(28)});
    dl->AddCircleFilled(c, r * (h.held ? 0.92f : 1.0f + 0.06f * h.hover), choice.color, 40);
    if (on) {
      const ImVec2 tick[] = {c + ImVec2(-S(5), S(0.5f)), c + ImVec2(-S(1.5f), S(4)), c + ImVec2(S(5), -S(4))};
      dl->AddPolyline(tick, 3, choice.on, 0, S(2));
    }
    const float w = draw::TextWidth(f.micro, Fs(f.micro), choice.title);
    dl->AddText(f.micro, Fs(f.micro), {c.x - w / 2, pos.y + 2 * r + S(8)}, Ink(on ? 1.0f : ink::kSecondary + (1 - ink::kSecondary) * h.hover), choice.title);
    if (h.pressed && !on) {
      theme::SetAccent(choice.id);
      g.app->settings.accent = choice.id;
      SaveSettings(g.app->settings);
    }
    ImGui::PopID();
  }
}

void SettingsDialog(const Fonts& f, float W, float H) {
  const ImVec2 size{S(440), S(468)};
  if (BeginDialog("##settings", g.openSettings, size, W, H)) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetWindowPos();
    const float x = p.x + S(28), w = size.x - S(56);
    float y = p.y + S(26);
    Heading(dl, f.title, tk::type::kTitle, {x, y}, Ink(1), "Settings");
    if (IconButton(dl, "##settingsclose", Icon::WinClose, {p.x + size.x - S(30), y + Fs(f.title) / 2}, S(30), S(10), ink::kSecondary)) ImGui::CloseCurrentPopup();
    y += Fs(f.title) + S(26);

    dl->AddText(f.caption, Fs(f.caption), {x, y}, Ink(ink::kSecondary), "Accent colour");
    y += Fs(f.caption) + S(14);
    AccentPicker(dl, f, {x - S(8), y}, w + S(16));
    y += S(28) + S(8) + Fs(f.micro) + S(14);
    dl->AddText(f.meta, Fs(f.meta), {x, y}, Ink(ink::kTertiary), "Used for the current song, likes, controls and highlights.");
    y += Fs(f.meta) + S(20);
    dl->AddLine({x, y}, {x + w, y}, col::kLineSubtle);
    y += S(20);

    dl->AddText(f.caption, Fs(f.caption), {x, y}, Ink(ink::kSecondary), "Updates");
    y += Fs(f.caption) + S(14);
    const bool available = update::Available();
    if (available) {
      dl->AddText(f.body, Fs(f.body), {x, y}, Ink(1), "Check for updates automatically");
      if (Toggle(dl, "##autoupdate", {x + w - S(40), y + (Fs(f.body) - S(24)) / 2}, g.app->settings.autoUpdate)) {
        g.app->settings.autoUpdate = !g.app->settings.autoUpdate;
        SaveSettings(g.app->settings);
        update::SetAutomatic(g.app->settings.autoUpdate);
      }
      y += Fs(f.body) + S(6);
      dl->AddText(f.meta, Fs(f.meta), {x, y}, Ink(ink::kTertiary), "Shortly after launch, then every six hours.");
    } else {
      dl->AddText(f.body, Fs(f.body), {x, y}, Ink(1), "Updates come with the installer");
      y += Fs(f.body) + S(6);
      dl->AddText(f.meta, Fs(f.meta), {x, y}, Ink(ink::kTertiary), "This copy wasn't installed, so it doesn't update itself.");
    }
    y += Fs(f.meta) + S(20);

    const std::string version = "som " SOM_VERSION;
    dl->AddText(f.body, Fs(f.body), {x, y}, Ink(ink::kSecondary), version.c_str());
    if (available) {
      const char* check = "Check now";
      const float cw = draw::TextWidth(f.label, Fs(f.label), check);
      if (LinkText(dl, "##checknow", f.label, Fs(f.label), {x + w - cw, y}, check, cw, 1.0f)) update::Check(true);
      y += Fs(f.body) + S(8);
      UpdateNotice(dl, f, {x + S(10), y}, w - S(10));
    }
    y = p.y + size.y - S(104);
    dl->AddLine({x, y}, {x + w, y}, col::kLineSubtle);
    y += S(20);
    dl->AddText(f.caption, Fs(f.caption), {x, y}, Ink(ink::kSecondary), "Account");
    y += Fs(f.caption) + S(12);
    const char* logout = "Log out";
    const float lw = draw::TextWidth(f.label, Fs(f.label), logout);
    draw::TextEllipsis(dl, f.body, Fs(f.body), {x, y}, Ink(1), g.app->settings.email.empty() ? "Signed in" : g.app->settings.email.c_str(), w - lw - S(20));
    if (LinkText(dl, "##settingslogout", f.label, Fs(f.label), {x + w - lw, y}, logout, lw, 1.0f)) {
      ImGui::CloseCurrentPopup();
      LogOut();
    }
    ImGui::EndPopup();
  }
}

// Clearing the history can't be undone, so it asks first.
void ClearRecentDialog(const Fonts& f, float W, float H) {
  const ImVec2 size{S(360), S(174)};
  if (!BeginDialog("##clearrecent", g.openClearRecent, size, W, H)) return;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetWindowPos();
  const float x = p.x + S(28);
  Heading(dl, f.title, tk::type::kTitle, {x, p.y + S(28)}, Ink(1), "Clear recently played?");
  dl->AddText(f.body, Fs(f.body), {x, p.y + S(60)}, Ink(ink::kSecondary), "Liked songs aren't affected.");
  const float y = p.y + size.y - S(28) - PillHeight();
  const float clearX = p.x + size.x - S(28) - PillWidth(f.label, "Clear", false);
  if (Pill(dl, "##clearcancel", f.label, {clearX - S(10) - PillWidth(f.label, "Cancel", false), y}, "Cancel", PillKind::Outline)) ImGui::CloseCurrentPopup();
  if (Pill(dl, "##clearconfirm", f.label, {clearX, y}, "Clear", PillKind::Primary)) {
    library::ClearRecent();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

// --- Transport bar -----------------------------------------------------------------------------

void Transport(ImDrawList* dl, const Fonts& f, const Frame& fr) {
  const ImVec2 min{0, fr.H - fr.bar}, max{fr.W, fr.H};
  const float W = fr.W, bar = fr.bar;
  dl->AddRectFilled(min, max, theme::kSurface);
  // The faint violet the reference leaves in the bar's corner.
  draw::Wisp(dl, {min.x - S(60), min.y + S(20)}, {min.x + S(520), max.y + S(60)}, g.auroraPhase, 0.16f, true);
  dl->AddLine({min.x, min.y + 0.5f}, {max.x, min.y + 0.5f}, col::kLine);

  const Song* current = g.app->player.Current();
  const Song s = current ? *current : Song{};
  const bool has = current != nullptr;
  const float cx = std::floor(W / 2), cy = std::floor(min.y + bar / 2);

  // Without the panel, the bar's top edge carries the progress line.
  if (!fr.panel) ProgressSlider(dl, "##barprogress", {0, min.y + S(1)}, W, S(2), false);

  // Left: what's playing.
  const float coverS = S(tk::size::kArtSm);
  const ImVec2 coverP{S(24), std::floor(min.y + (bar - coverS) / 2)};
  if (has) {
    const Hit cover = HitArea("##barcover", coverP, {coverS, coverS});
    Art(dl, s.artwork, s.albumId, coverP, coverS, S(tk::radius::kSm));
    if (cover.hover > 0.01f) {
      dl->AddRectFilled(coverP, coverP + ImVec2(coverS, coverS), draw::WithAlpha(col::kScrim, cover.hover * 0.75f), S(tk::radius::kSm));
      draw::DrawIcon(dl, Icon::Expand, coverP + ImVec2(coverS, coverS) / 2, S(20), Ink(cover.hover));
    }
    if (cover.pressed) OpenFull(false);
  } else {
    draw::Cover(dl, coverP, coverS, 0, S(tk::radius::kSm), -1);
  }
  const float tx = coverP.x + coverS + S(16);
  const float textRoom = cx - S(196) - tx - (fr.panel ? 0 : S(36));
  const float titleY = cy - S(19);
  if (has) {
    const float badge = s.explicit_ ? S(19) : 0;
    const float titleW = std::min(draw::TextWidth(f.bodyStrong, Fs(f.bodyStrong), s.title.c_str()), textRoom - badge);
    if (LinkText(dl, "##bartitle", f.bodyStrong, Fs(f.bodyStrong), {tx, titleY}, s.title, textRoom - badge, 1.0f) && s.albumId) Go({View::Album, s.albumId});
    if (s.explicit_) ExplicitBadge(dl, f, {tx + titleW + S(6), titleY + S(2)}, S(13));
    if (LinkText(dl, "##barartist", f.meta, Fs(f.meta), {tx, titleY + S(22)}, s.artist, textRoom, ink::kSecondary) && s.artistId) Go({View::Artist, s.artistId});
    if (!fr.panel && LikeButton(dl, "##barlike", library::IsLiked(s.id), {tx + titleW + badge + S(22), titleY + Fs(f.bodyStrong) / 2}, S(30), S(16)))
      library::ToggleLike(s);
  } else {
    dl->AddText(f.bodyStrong, Fs(f.bodyStrong), {tx, titleY}, Ink(ink::kSecondary), "Not playing");
    dl->AddText(f.meta, Fs(f.meta), {tx, titleY + S(22)}, Ink(ink::kTertiary), "Pick a song to start.");
  }

  // Centre: the transport, as in the reference.
  const float step = S(74);
  if (IconButton(dl, "##shuffle", Icon::Shuffle, {cx - 2 * step, cy}, S(38), S(20), 1.0f, g.app->player.Shuffle(), has)) g.app->player.ToggleShuffle();
  if (IconButton(dl, "##prev", Icon::Previous, {cx - step, cy}, S(40), S(22), 1.0f, false, has)) g.app->player.Previous();
  if (PlayDisc(dl, "##play", {cx, cy}, S(tk::size::kControlLg), Playing(), has)) g.app->player.Toggle();
  if (IconButton(dl, "##next", Icon::Next, {cx + step, cy}, S(40), S(22), 1.0f, false, has)) g.app->player.Next();
  if (IconButton(dl, "##repeat", g.app->player.Repeat() == Player::RepeatMode::One ? Icon::RepeatOne : Icon::Repeat, {cx + 2 * step, cy}, S(38), S(20), 1.0f, g.app->player.Repeat() != Player::RepeatMode::Off, has))
    g.app->player.CycleRepeat();

  // Right: lyrics, queue, volume and the full player.
  const float expandX = W - S(36);
  if (IconButton(dl, "##fullplayer", Icon::Expand, {expandX, cy}, S(36), S(18), 1.0f, false, has)) OpenFull(false);
  if (ImGui::IsItemHovered() && has) ImGui::SetTooltip("Full player (F11 for full screen)");
  const float lyricsX = expandX - S(46);
  if (IconButton(dl, "##lyricsbutton", Icon::Lyrics, {lyricsX, cy}, S(36), S(19), g.lyricsOpen ? 1.0f : 0.85f, g.lyricsOpen)) ToggleLyrics();
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Lyrics (Ctrl+Shift+L)");
  const float vw = S(112), vx = lyricsX - S(34) - vw;
  const bool muted = g.app->player.Muted() || g.app->player.Volume() <= 0.001f;
  float volume = muted ? 0.0f : g.app->player.Volume();
  bool volumeReleased = false;
  if (Slider(dl, "##volume", {vx, cy}, vw, volume, volumeReleased, S(3)) && std::fabs(volume - g.app->player.Volume()) > 0.004f)
    g.app->player.SetVolume(volume);
  if (IconButton(dl, "##mute", muted ? Icon::VolumeMuted : Icon::Volume, {vx - S(24), cy}, S(34), S(20), 1.0f)) g.app->player.ToggleMute();
  if (IconButton(dl, "##queue", Icon::Queue, {vx - S(68), cy}, S(36), S(19), g.queueOpen ? 1.0f : 0.85f, g.queueOpen)) ToggleQueue();
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Up next (Ctrl+Shift+U)");
}

// --- Full player -------------------------------------------------------------------------------
// The Mac app's full-window player: the cover blurred into the backdrop, the cover and controls on
// the left, large synced lyrics (or Up next) on the right. F11 opens it full screen.

// The cover magnified, blurred and laid over black. ImGui has no blur, so the smallest artwork is
// stretched (bilinear filtering softens it) and drawn as a ring of offset, translucent copies.
void Backdrop(ImDrawList* dl, ImVec2 min, ImVec2 max, const std::string& url, float alpha) {
  if (url.empty() || alpha <= 0.001f) return;
  float fade = 0;
  const ImTextureID tex = artwork::Get(url, 64, &fade);
  if (!tex) return;
  const float side = std::max(max.x - min.x, max.y - min.y) * 1.6f;
  const ImVec2 span{(max.x - min.x) / side, (max.y - min.y) / side};
  constexpr int kTaps = 8;
  const float a = 1.0f - std::pow(1.0f - alpha * fade, 1.0f / (kTaps + 1));
  for (int i = 0; i <= kTaps; ++i) {
    const float t = i * 2 * kPi / kTaps;
    const ImVec2 offset = i == kTaps ? ImVec2(0, 0) : ImVec2(std::cos(t), std::sin(t)) * 0.035f;
    const ImVec2 uv0 = ImVec2(0.5f, 0.5f) - span * 0.5f + offset;
    dl->AddImage(tex, min, max, uv0, uv0 + span, Ink(a));
  }
}

// Text softened by `blur` pixels: a centre copy and a ring of faint copies around it.
void SoftText(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, float alpha, const char* text, float wrap, float blur) {
  if (blur < 0.35f) {
    dl->AddText(font, size, pos, Ink(alpha), text, nullptr, wrap);
    return;
  }
  constexpr int kTaps = 6;
  const ImU32 color = Ink(1.0f - std::pow(1.0f - alpha, 1.0f / (kTaps + 1)));
  dl->AddText(font, size, pos, color, text, nullptr, wrap);
  for (int i = 0; i < kTaps; ++i) {
    const float t = (i + 0.5f) * 2 * kPi / kTaps;
    dl->AddText(font, size, pos + ImVec2(std::cos(t), std::sin(t)) * blur, color, text, nullptr, wrap);
  }
}

void FadeEdges(ImDrawList* dl, int firstVertex, float top, float bottom, float edge) {
  for (int i = firstVertex; i < dl->VtxBuffer.Size; ++i) {
    ImDrawVert& v = dl->VtxBuffer[i];
    const float t = std::clamp(std::min(v.pos.y - top, bottom - v.pos.y) / edge, 0.0f, 1.0f);
    if (t < 1.0f) v.col = draw::WithAlpha(v.col, t * t * (3 - 2 * t));
  }
}

// Big synced lyrics that follow the song with the current line near the middle. Lines fade and
// soften with distance from it; hovering one sharpens it, clicking seeks there. Scrolling reads
// ahead, and following resumes a few seconds later.
void FullLyrics(ImDrawList* dl, ImFont* font, float size, const LyricsPage& lyrics, ImVec2 min, ImVec2 max, bool motion, bool snap) {
  const double now = g.app->player.DisplayTime();
  const int active = catalog::ActiveLyricLine(lyrics.lines, now);
  const float width = max.x - min.x, viewport = max.y - min.y, anchor = viewport * 0.42f;
  const float gap = size * 0.9f;
  const ImGuiIO& io = ImGui::GetIO();
  if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(min, max) && io.MouseWheel != 0) {
    g.fullScroll -= io.MouseWheel * S(90);
    g.fullManualAt = ImGui::GetTime();
  }

  const int n = (int)lyrics.lines.size();
  std::vector<float> tops(n), heights(n);
  float y = 0;
  for (int i = 0; i < n; ++i) {
    const std::string& text = lyrics.lines[i].text;
    tops[i] = y;
    heights[i] = font->CalcTextSizeA(size, FLT_MAX, width, text.empty() ? "\xE2\x80\xA2" : text.c_str()).y;
    y += heights[i] + gap;
  }
  const float minScroll = n ? heights[0] / 2 - anchor : 0;
  const float maxScroll = n ? std::max(minScroll, tops[n - 1] + heights[n - 1] / 2 - anchor) : 0;
  const int focus = std::max(active, 0);
  const float target = n ? tops[focus] + heights[focus] / 2 - anchor : 0;
  if (ImGui::GetTime() - g.fullManualAt > 3.0) {
    const bool jump = snap || !motion || std::fabs(now - g.fullLastTime) > 1.5;
    float next = jump ? target : g.fullScroll + (target - g.fullScroll) * (1 - std::exp(-7.0f * io.DeltaTime));
    if (std::fabs(target - next) < S(0.5f)) next = target;
    else g.animating = true;
    g.fullScroll = next;
  }
  g.fullScroll = std::clamp(g.fullScroll, minScroll, maxScroll);
  g.fullLastTime = now;

  dl->PushClipRect(min, max, true);
  const int firstVertex = dl->VtxBuffer.Size;
  for (int i = 0; i < n; ++i) {
    const ImVec2 pos{min.x, min.y + tops[i] - g.fullScroll};
    if (pos.y > max.y || pos.y + heights[i] < min.y) continue;
    const LyricLine& line = lyrics.lines[i];
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(pos);
    const bool clicked = ImGui::InvisibleButton("##fullline", {width, std::max(heights[i], 1.0f)});
    const bool hovered = ImGui::IsItemHovered() && g.app->player.Loaded();
    if (clicked && g.app->player.Loaded()) {
      g.app->player.Seek(line.time);
      g.fullManualAt = -100;
    }
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const int distance = active < 0 ? 3 : std::abs(i - active);
    float alpha = distance == 0 ? 1.0f : std::max(0.25f, 0.55f - distance * 0.08f);
    float blur = motion ? std::min(distance * 1.6f, 7.0f) : 0.0f;
    if (hovered) { alpha = std::max(alpha, 0.8f); blur = 0; }
    alpha = Anim(ImGui::GetID("##alpha"), alpha, 8.0f);
    blur = Anim(ImGui::GetID("##blur"), blur, 8.0f);
    SoftText(dl, font, size, pos, alpha, line.text.empty() ? "\xE2\x80\xA2 \xE2\x80\xA2 \xE2\x80\xA2" : line.text.c_str(), width, S(blur));
    ImGui::PopID();
  }
  FadeEdges(dl, firstVertex, min.y, max.y, viewport * 0.12f);
  dl->PopClipRect();
}

// Lyrics without timestamps: one scrollable block.
void FullPlainLyrics(ImDrawList* dl, ImFont* font, float size, const std::string& text, ImVec2 min, ImVec2 max) {
  const float width = max.x - min.x, pad = S(90);
  const float height = font->CalcTextSizeA(size, FLT_MAX, width, text.c_str()).y;
  const ImGuiIO& io = ImGui::GetIO();
  if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(min, max) && io.MouseWheel != 0) g.fullScroll -= io.MouseWheel * S(90);
  g.fullScroll = std::clamp(g.fullScroll, 0.0f, std::max(0.0f, height + 2 * pad - (max.y - min.y)));
  dl->PushClipRect(min, max, true);
  const int firstVertex = dl->VtxBuffer.Size;
  dl->AddText(font, size, {min.x, min.y + pad - g.fullScroll}, Ink(0.85f), text.c_str(), nullptr, width);
  FadeEdges(dl, firstVertex, min.y, max.y, (max.y - min.y) * 0.12f);
  dl->PopClipRect();
}

void CenteredNote(ImDrawList* dl, ImFont* font, ImVec2 min, ImVec2 max, const char* text, float alpha) {
  const float size = Fs(font);
  const float w = draw::TextWidth(font, size, text);
  dl->AddText(font, size, {(min.x + max.x - w) / 2, (min.y + max.y - size) / 2}, Ink(alpha), text);
}

void FullLyricsPanel(ImDrawList* dl, const Fonts& f, float size, const Song& song, ImVec2 min, ImVec2 max, bool snap) {
  const LyricsPage& lyrics = catalog::GetLyrics(song);
  if (lyrics.state == Load::Idle || lyrics.state == Load::Loading) {
    g.animating = true;
    CenteredNote(dl, f.title, min, max, "Finding lyrics\xE2\x80\xA6", 0.35f + 0.15f * std::sin(Time() * 3.0f));
  } else if (lyrics.state == Load::Failed) {
    const ImVec2 mid = (min + max) / 2;
    CenteredNote(dl, f.title, min, {max.x, max.y - S(60)}, "Lyrics couldn't load.", ink::kSecondary);
    const float pw = PillWidth(f.label, "Try again", true);
    if (Pill(dl, "##fulllyricsretry", f.label, {mid.x - pw / 2, mid.y}, "Try again", PillKind::Outline, true, Icon::Repeat)) catalog::RetryLyrics(song);
  } else if (lyrics.instrumental) {
    CenteredNote(dl, f.title, min, max, "Instrumental", ink::kSecondary);
  } else if (!lyrics.lines.empty()) {
    FullLyrics(dl, f.hero, size, lyrics, min, max, Motion(), snap);
  } else if (!lyrics.text.empty()) {
    FullPlainLyrics(dl, f.hero, size * 0.7f, lyrics.text, min, max);
  } else {
    CenteredNote(dl, f.title, min, max, "No lyrics", ink::kSecondary);
  }
}

// Up next, as in the queue drawer: click to play, drag to reorder, x to remove, right-click for more.
void FullQueue(ImDrawList* dl, const Fonts& f, ImVec2 min, ImVec2 max) {
  const ImGuiIO& io = ImGui::GetIO();
  const bool dragging = ImGui::GetDragDropPayload() != nullptr; // the wheel still scrolls, and no row is culled
  if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(min, max) && io.MouseWheel != 0)
    g.fullQueueScroll -= io.MouseWheel * S(90);
  const auto upcoming = g.app->player.Queue();
  const Song* current = g.app->player.Current();
  const float rowH = S(60), w = max.x - min.x, x = min.x;
  const float cap = Fs(f.caption);
  const float content = Fs(f.title) + S(46) + (current ? cap + S(10) + rowH + S(24) : 0) + cap + S(10) +
                        std::max<size_t>(upcoming.size(), 1) * rowH;
  g.fullQueueScroll = std::clamp(g.fullQueueScroll, 0.0f, std::max(0.0f, content - (max.y - min.y)));
  dl->PushClipRect(min, max, true);
  float y = min.y - g.fullQueueScroll;
  Heading(dl, f.title, tk::type::kTitle, {x, y}, Ink(1), "Up next");
  y += Fs(f.title) + S(8);
  dl->AddText(f.meta, Fs(f.meta), {x, y}, Ink(ink::kSecondary), QueueMode());
  y += S(38);

  QueueEdit edit;
  auto row = [&](const Song& s, bool isCurrent, size_t index = 0) {
    const ImVec2 a{x, y}, b{x + w, y + rowH - S(4)};
    if (dragging || (b.y >= min.y && a.y <= max.y)) {
      const Hit hit = HitArea("##fullrow", a, {w - (isCurrent ? 0 : S(44)), b.y - a.y});
      if (!isCurrent) QueueDrag(dl, upcoming, index, a, b, edit);
      if (isCurrent || hit.hover > 0.001f) dl->AddRectFilled(a, b, Ink(isCurrent ? 0.08f : 0.06f * hit.hover), S(tk::radius::kMd));
      Art(dl, s.artwork, s.albumId, {x + S(8), y + S(8)}, S(tk::size::kArtXs), S(tk::radius::kXs));
      const float tx = x + S(62), tw = w - S(62) - S(60);
      draw::TextEllipsis(dl, f.label, Fs(f.label), {tx, y + S(10)}, Ink(1), s.title.c_str(), tw);
      draw::TextEllipsis(dl, f.meta, Fs(f.meta), {tx, y + S(30)}, Ink(ink::kSecondary), s.artist.c_str(), tw);
      if (isCurrent && Playing()) {
        draw::Waveform(dl, {x + w - S(32), y + S(28)}, S(12), S(1.5f), S(1.5f), 4, Time(), true, Ink(0.85f));
      } else if (isCurrent) {
        const std::string time = Clock(s.durationMs / 1000.0);
        const float tw2 = draw::TextWidth(f.meta, Fs(f.meta), time.c_str());
        dl->AddText(f.meta, Fs(f.meta), {x + w - S(14) - tw2, y + (rowH - S(4) - Fs(f.meta)) / 2}, Ink(ink::kSecondary), time.c_str());
      } else if (IconButton(dl, "##fullremove", Icon::WinClose, {x + w - S(22), y + (rowH - S(4)) / 2}, S(30), S(10), ink::kSecondary)) {
        edit.remove = upcoming[index].id;
      }
      if (hit.pressed) { if (isCurrent) g.app->player.Toggle(); else edit.play = upcoming[index].id; }
      if (!isCurrent) QueueActions(f, upcoming, index, hit.rightClicked, edit);
      else if (hit.rightClicked) OpenSongMenu(s);
    }
    y += rowH;
  };

  if (current) {
    dl->AddText(f.caption, Fs(f.caption), {x, y}, Ink(ink::kSecondary), "Now playing");
    y += cap + S(10);
    const Song copy = *current;
    ImGui::PushID("current");
    row(copy, true);
    ImGui::PopID();
    y += S(24);
  }
  dl->AddText(f.caption, Fs(f.caption), {x, y}, Ink(ink::kSecondary), "Next");
  y += cap + S(10);
  if (upcoming.empty()) dl->AddText(f.meta, Fs(f.meta), {x, y + S(4)}, Ink(ink::kSecondary), "Nothing queued. Play a list, or right-click a song.");
  for (size_t i = 0; i < upcoming.size(); ++i) {
    ImGui::PushID(std::to_string(upcoming[i].id).c_str());
    row(upcoming[i].song, false, i);
    ImGui::PopID();
  }
  dl->PopClipRect();
  edit.Apply();
}

// A frosted capsule, standing in for the Mac's ultra-thin material.
void Glass(ImDrawList* dl, ImVec2 a, ImVec2 b, float hover = 0) {
  const float r = (b.y - a.y) / 2;
  dl->AddRectFilled(a, b, Ink(0.08f + 0.05f * hover), r);
  dl->AddRect(a, b, Ink(0.10f), r, 0, S(1));
}

bool GlassButton(ImDrawList* dl, const char* id, Icon icon, ImVec2 pos, ImVec2 size, float iconSize) {
  const Hit h = HitArea(id, pos, size);
  Glass(dl, pos, pos + size, h.hover);
  draw::DrawIcon(dl, icon, pos + size * 0.5f, iconSize * (h.held ? 0.92f : 1.0f), Ink(0.88f + 0.12f * h.hover));
  return h.pressed;
}

bool CircleButton(ImDrawList* dl, const char* id, Icon icon, ImVec2 c, float r, float iconSize, ImU32 color = Ink(1)) {
  const Hit h = HitArea(id, c - ImVec2(r, r), {2 * r, 2 * r});
  dl->AddCircleFilled(c, r, Ink(0.18f + 0.08f * h.hover), 32);
  draw::DrawIcon(dl, icon, c, iconSize * (h.held ? 0.9f : 1.0f), color);
  return h.pressed;
}

// A bare transport glyph with a generous hit area; `alpha` dims toggles that are off.
bool Glyph(ImDrawList* dl, const char* id, Icon icon, ImVec2 c, float size, float alpha) {
  const float box = std::max(size * 1.25f, S(44));
  const Hit h = HitArea(id, c - ImVec2(box, box) * 0.5f, {box, box});
  const float scale = h.held ? 0.9f : 1.0f + 0.06f * h.hover;
  draw::DrawIcon(dl, icon, c, size * scale, Ink(std::min(1.0f, alpha + 0.2f * h.hover)));
  return h.pressed;
}

// A thick, draggable progress bar with elapsed and remaining time beneath.
void FullScrubber(ImDrawList* dl, const Fonts& f, ImVec2 pos, float width) {
  const double duration = std::max(1.0, g.app->player.Duration());
  const Hit h = HitArea("##fullseek", pos, {width, S(16)});
  const bool released = ImGui::IsItemDeactivated();
  if (h.held && g.app->player.Loaded()) {
    g.fullSeeking = true;
    g.fullSeekFraction = std::clamp((ImGui::GetMousePos().x - pos.x) / width, 0.0f, 1.0f);
  }
  if (released && g.fullSeeking) {
    g.app->player.Seek(g.fullSeekFraction * duration);
    g.fullSeeking = false;
  }
  const float fraction = g.fullSeeking ? g.fullSeekFraction : (float)std::clamp(g.app->player.DisplayTime() / duration, 0.0, 1.0);
  const float grow = Anim(ImGui::GetID("##fullseekgrow"), h.hovered || h.held ? 1.0f : 0.0f);
  const float t = S(7) + S(3) * grow, cy = pos.y + S(8);
  dl->AddRectFilled({pos.x, cy - t / 2}, {pos.x + width, cy + t / 2}, Ink(0.22f), t / 2);
  if (fraction > 0) dl->AddRectFilled({pos.x, cy - t / 2}, {pos.x + std::max(t, width * fraction), cy + t / 2}, Ink(0.85f), t / 2);
  const double time = fraction * duration;
  const bool has = g.app->player.Current() != nullptr;
  const std::string elapsed = Clock(time), remaining = has ? "-" + Clock(duration - time) : "0:00";
  const float rw = draw::TextWidth(f.micro, Fs(f.micro), remaining.c_str());
  dl->AddText(f.micro, Fs(f.micro), {pos.x, pos.y + S(22)}, Ink(ink::kSecondary), elapsed.c_str());
  dl->AddText(f.micro, Fs(f.micro), {pos.x + width - rw, pos.y + S(22)}, Ink(ink::kSecondary), remaining.c_str());
}

// Cover, details and transport, `cover` wide, starting at `pos`.
void FullControls(ImDrawList* dl, const Fonts& f, const Song& s, ImVec2 pos, float cover) {
  const float x = pos.x;
  float y = pos.y;
  for (int k = 1; k <= 6; ++k) {
    const float e = S(5.0f * k);
    dl->AddRectFilled(pos + ImVec2(-e, S(16) - e), pos + ImVec2(cover + e, cover + S(16) + e), IM_COL32(0, 0, 0, 22), S(6) + e);
  }
  Art(dl, s.artwork, s.albumId, pos, cover, S(tk::radius::kLg));
  y += cover + S(22);

  const float titleSize = Fs(f.title) * 0.9f;
  const float textW = cover - S(84);
  const float badge = s.explicit_ ? S(20) : 0;
  const float titleW = std::min(draw::TextWidth(f.title, titleSize, s.title.c_str()), textW - badge);
  if (LinkText(dl, "##fulltitle", f.title, titleSize, {x, y}, s.title, textW - badge, 1.0f) && s.albumId) {
    CloseFull();
    Go({View::Album, s.albumId});
  }
  if (s.explicit_) ExplicitBadge(dl, f, {x + titleW + S(6), y + S(2)}, S(14));
  const std::string sub = s.album.empty() ? s.artist : s.artist + " \xE2\x80\x94 " + AlbumTitle(s.album);
  draw::TextEllipsis(dl, f.body, Fs(f.body), {x, y + S(25)}, Ink(0.8f), sub.c_str(), textW);
  const bool liked = library::IsLiked(s.id);
  if (CircleButton(dl, "##fulllike", liked ? Icon::HeartFilled : Icon::Heart, {x + cover - S(53), y + S(18)}, S(15), S(15), liked ? Accent() : Ink(1)))
    library::ToggleLike(s);
  if (CircleButton(dl, "##fullmore", Icon::Ellipsis, {x + cover - S(15), y + S(18)}, S(15), S(16))) OpenSongMenu(s);
  y += S(48) + S(16);

  FullScrubber(dl, f, {x, y}, cover);
  y += S(40) + S(26);

  const float step = (cover - S(44)) / 4;
  const ImVec2 c0{x + S(22), y};
  if (Glyph(dl, "##fullshuffle", Icon::Shuffle, c0, S(22), g.app->player.Shuffle() ? 1.0f : 0.5f)) g.app->player.ToggleShuffle();
  if (Glyph(dl, "##fullprev", Icon::Previous, c0 + ImVec2(step, 0), S(32), 1.0f)) g.app->player.Previous();
  const ImVec2 playC = c0 + ImVec2(2 * step, 0);
  if (Glyph(dl, "##fullplay", Playing() ? Icon::Pause : Icon::Play, playC, S(46), 1.0f)) g.app->player.Toggle();
  if (g.app->player.Matching()) {
    const float t = Time() * 5.0f;
    dl->PathArcTo(playC, S(30), t, t + 1.9f, 32);
    dl->PathStroke(Ink(0.6f), 0, S(2));
    g.animating = true;
  }
  if (Glyph(dl, "##fullnext", Icon::Next, c0 + ImVec2(3 * step, 0), S(32), 1.0f)) g.app->player.Next();
  if (Glyph(dl, "##fullrepeat", g.app->player.Repeat() == Player::RepeatMode::One ? Icon::RepeatOne : Icon::Repeat, c0 + ImVec2(4 * step, 0), S(22),
            g.app->player.Repeat() == Player::RepeatMode::Off ? 0.5f : 1.0f))
    g.app->player.CycleRepeat();
}

void FullPlayer(const Fonts& f, float W, float H, float open) {
  ImGui::SetNextWindowPos({0, 0});
  ImGui::SetNextWindowSize({W, H});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
  ImGui::Begin("##full", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
               ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav);
  ImGui::PopStyleVar();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::BeginDisabled(!g.fullOpen); // fading out: the interface beneath is live again
  const Song* current = g.app->player.Current();

  // Backdrop, crossfading between songs.
  const std::string url = current ? current->artwork : "";
  if (url != g.backdrop) {
    g.backdropOld = g.backdrop;
    g.backdrop = url;
    g.backdropAt = ImGui::GetTime();
  }
  const float change = (float)std::clamp((ImGui::GetTime() - g.backdropAt) / tk::duration::kCrossfade, 0.0, 1.0);
  if (change < 1.0f) g.animating = true;
  dl->AddRectFilled({0, 0}, {W, H}, IM_COL32(0, 0, 0, 255));
  if (change < 1.0f) Backdrop(dl, {0, 0}, {W, H}, g.backdropOld, 1.0f);
  Backdrop(dl, {0, 0}, {W, H}, g.backdrop, change);
  dl->AddRectFilled({0, 0}, {W, H}, IM_COL32(0, 0, 0, 140));

  // Top bar: close and full screen on the left; volume (and the window buttons) on the right.
  const float barH = S(54), capH = S(34), top = S(10);
  float right = W - S(16);
  if (!g.fullscreen) right = WindowControls(dl, W, S(44)) - S(10);
  if (GlassButton(dl, "##fullclose", Icon::ChevronDown, {S(16), top}, {S(52), capH}, S(16))) CloseFull();
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Close full player (Esc)");
  if (GlassButton(dl, "##fullscreen", g.fullscreen ? Icon::Contract : Icon::Expand, {S(76), top}, {S(46), capH}, S(15))) SetFullscreen(!g.fullscreen);
  if (ImGui::IsItemHovered()) ImGui::SetTooltip(g.fullscreen ? "Exit full screen (F11)" : "Full screen (F11)");
  const float volW = S(166), volX = right - volW;
  Glass(dl, {volX, top}, {right, top + capH});
  const bool muted = g.app->player.Muted() || g.app->player.Volume() <= 0.001f;
  if (IconButton(dl, "##fullmute", muted ? Icon::VolumeMuted : Icon::Volume, {volX + S(26), top + capH / 2}, S(30), S(16), 0.85f)) g.app->player.ToggleMute();
  float volume = muted ? 0.0f : g.app->player.Volume();
  bool volumeReleased = false;
  if (Slider(dl, "##fullvolume", {volX + S(48), top + capH / 2}, volW - S(66), volume, volumeReleased, S(2), false) && std::fabs(volume - g.app->player.Volume()) > 0.004f)
    g.app->player.SetVolume(volume);
  if (g.fullOpen) {
    // Drag the window by the clear band between the capsules; full screen has nothing to drag.
    g.chrome.caption = g.fullscreen ? RECT{} : RECT{(LONG)S(132), 0, (LONG)(volX - S(10)), (LONG)barH};
    for (RECT& hole : g.chrome.holes) hole = {};
    if (g.fullscreen) g.chrome.controls = {};
  }

  // Lyrics / Up next toggle, bottom right.
  const ImVec2 segSize{S(44), S(30)};
  const ImVec2 seg{W - S(16) - 2 * segSize.x - S(8), H - S(16) - segSize.y - S(8)};
  Glass(dl, seg, seg + ImVec2(2 * segSize.x + S(8), segSize.y + S(8)));
  for (int i = 0; i < 2; ++i) {
    const bool on = (i == 1) == g.fullQueue;
    const ImVec2 a = seg + ImVec2(S(4) + i * segSize.x, S(4));
    const Hit h = HitArea(i == 0 ? "##fulltablyrics" : "##fulltabqueue", a, segSize);
    if (on) dl->AddRectFilled(a, a + segSize, Accent(), segSize.y / 2);
    else if (h.hover > 0.001f) dl->AddRectFilled(a, a + segSize, Ink(0.08f * h.hover), segSize.y / 2);
    draw::DrawIcon(dl, i == 0 ? Icon::Lyrics : Icon::Queue, a + segSize * 0.5f, S(16), on ? OnAccent() : Ink(0.85f));
    if (h.hovered) ImGui::SetTooltip(i == 0 ? "Lyrics" : "Up next");
    if (h.pressed) g.fullQueue = i == 1;
  }

  if (!current) {
    CenteredNote(dl, f.body, {0, 0}, {W, H}, "Nothing playing", ink::kSecondary);
  } else {
    const Song s = *current;
    const bool snap = g.fullSongId != s.id;
    if (snap) { g.fullSongId = s.id; g.fullScroll = 0; g.fullManualAt = -100; }
    const float half = W / 2;
    const float cover = std::max(S(200), std::min({H * 0.56f, half * 0.72f, H - S(330)}));
    const float block = cover + S(22) + S(64) + S(66);
    FullControls(dl, f, s, {std::floor((half - cover) / 2 + S(12)), std::floor(std::max(barH + S(8), (H - block) / 2 - S(6)))}, cover);

    const float pad = std::clamp(W * 0.045f, S(28), S(60));
    const ImVec2 panelMin{half + pad * 0.5f, barH + S(6)}, panelMax{W - pad, H - S(62)};
    if (g.fullQueue) {
      FullQueue(dl, f, panelMin + ImVec2(0, S(24)), panelMax);
    } else {
      const float lyricSize = Fs(f.hero) * std::clamp(std::min(W / S(1650), H / S(1075)), 0.58f, 1.0f);
      FullLyricsPanel(dl, f, lyricSize, s, panelMin, panelMax, snap);
      if (LinkText(dl, "##fulllrclib", f.micro, Fs(f.micro), {panelMin.x, H - S(36)}, "Lyrics by LRCLIB", S(120), ink::kSecondary))
        OpenUrl("https://lrclib.net");
    }
  }

  ImGui::EndDisabled();
  if (g.fullOpen) SongMenu(f);
  // Fade in over (and out to) the interface beneath.
  if (open < 1.0f)
    for (ImDrawVert& v : dl->VtxBuffer) v.col = draw::WithAlpha(v.col, open);
  ImGui::End();
}

void ErrorToast(const Fonts& f, float left, float right, float bottom) {
  if (g.app->player.ErrorSerial() != g.errorSeen) { g.errorSeen = g.app->player.ErrorSerial(); g.errorShownAt = ImGui::GetTime(); }
  const double age = ImGui::GetTime() - g.errorShownAt;
  const std::string& message = g.app->player.Error();
  if (age > 6.0 || message.empty()) return;
  const float alpha = (float)std::clamp(std::min(age / 0.2, (6.0 - age) / 0.4), 0.0, 1.0);
  g.animating = true;
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  const float tw = draw::TextWidth(f.body, Fs(f.body), message.c_str());
  const ImVec2 size{tw + S(40), S(42)};
  const ImVec2 a{(left + right - size.x) / 2, bottom - size.y - S(18) + S(6) * (1 - alpha)};
  dl->AddRectFilled(a, a + size, draw::WithAlpha(theme::kSurface3, alpha), size.y / 2);
  dl->AddRect(a, a + size, Ink(ink::kLine * alpha), size.y / 2, 0, S(1));
  dl->AddText(f.body, Fs(f.body), a + ImVec2(S(20), (size.y - Fs(f.body)) / 2), Ink(alpha), message.c_str());
}

void Shortcuts() {
  const ImGuiIO& io = ImGui::GetIO();
  if (DialogOpen()) return;
  const auto pressed = [](ImGuiKey key) { return ImGui::IsKeyPressed(key, false); };
  if (pressed(ImGuiKey_F11)) {
    if (g.fullscreen) CloseFull();
    else OpenFull(true);
    return;
  }
  if (io.KeyCtrl && io.KeyShift) {
    if (pressed(ImGuiKey_F)) { if (g.fullOpen) CloseFull(); else OpenFull(false); }
    // In the full player these switch its right-hand side instead of opening a drawer.
    if (pressed(ImGuiKey_L)) { if (g.fullOpen) g.fullQueue = false; else ToggleLyrics(); }
    if (pressed(ImGuiKey_U)) { if (g.fullOpen) g.fullQueue = true; else ToggleQueue(); }
    if (io.WantTextInput) return; // Ctrl+Shift+arrows select text
    if (pressed(ImGuiKey_S)) g.app->player.ToggleShuffle();
    if (pressed(ImGuiKey_R)) g.app->player.CycleRepeat();
    if (pressed(ImGuiKey_DownArrow)) g.app->player.ToggleMute();
    return;
  }
  if (io.KeyCtrl) {
    if (pressed(ImGuiKey_F)) { CloseFull(); g.focusSearch = true; Go({View::Search}); return; }
    if (pressed(ImGuiKey_Comma)) { CloseFull(); g.openSettings = true; return; }
    const View sections[] = {View::Home, View::Discover, View::Artists, View::Library}; // the sidebar, top to bottom
    for (int i = 0; i < 4; ++i)
      if (pressed((ImGuiKey)(ImGuiKey_1 + i))) { CloseFull(); Go({sections[i]}); return; }
  }
  if (g.fullOpen) {
    if (ImGui::IsMouseClicked(3) || (io.KeyAlt && pressed(ImGuiKey_LeftArrow))) { CloseFull(); return; }
  } else {
    if (ImGui::IsMouseClicked(3)) Back();
    if (ImGui::IsMouseClicked(4)) Forward();
    if (io.KeyAlt && pressed(ImGuiKey_LeftArrow)) { Back(); return; }
    if (io.KeyAlt && pressed(ImGuiKey_RightArrow)) { Forward(); return; }
  }
  if (io.WantTextInput) return;
  if (pressed(ImGuiKey_Escape) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) { // an open menu closes itself first
    if (g.fullOpen) CloseFull();
    else { g.queueOpen = false; g.lyricsOpen = false; }
  }
  if (pressed(ImGuiKey_Space)) g.app->player.Toggle();
  if (io.KeyCtrl && pressed(ImGuiKey_RightArrow)) g.app->player.Next();
  else if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_RightArrow) && g.app->player.Loaded()) g.app->player.Seek(g.app->player.DisplayTime() + 5);
  if (io.KeyCtrl && pressed(ImGuiKey_LeftArrow)) g.app->player.Previous();
  else if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_LeftArrow) && g.app->player.Loaded()) g.app->player.Seek(g.app->player.DisplayTime() - 5);
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_UpArrow)) g.app->player.SetVolume(g.app->player.Volume() + 0.05f);
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_DownArrow)) g.app->player.SetVolume(g.app->player.Volume() - 0.05f);
  if (pressed(ImGuiKey_L))
    if (const Song* s = g.app->player.Current()) library::ToggleLike(*s);
}

Frame Measure(float W, float H) {
  Frame fr;
  fr.W = W;
  fr.H = H;
  fr.side = S(tk::layout::kSidebar);
  fr.top = S(tk::layout::kTopbar);
  fr.bar = S(tk::layout::kTransport);
  fr.panel = W >= S(tk::layout::kPanelMinWindow);
  const float edge = S(tk::space::k6);
  fr.panelMin = {W - edge - S(tk::layout::kPanel), fr.top + S(20)};
  fr.panelMax = {W - edge, H - fr.bar - edge};
  return fr;
}

} // namespace

void AppInit(HWND hwnd, ID3D11Device* device) {
  g.hwnd = hwnd;
  g.app = std::make_unique<AppModel>();
  catalog::g_catalog = &g.app->catalog;
  catalog::g_lyrics = &g.app->lyrics;
  library::g_library = &g.app->library;
  theme::SetAccent(g.app->settings.accent);
  artwork::Init(device);
  artwork::SetCovers([](std::string id, int size) { return g.app->musicServer.CoverArt(std::move(id), size); });
  g.app->onServerChanged = [] { artwork::ForgetCovers(); };
  const size_t userLen = std::min(g.app->settings.email.size(), sizeof g.loginUser - 1);
  memcpy(g.loginUser, g.app->settings.email.data(), userLen);
  g.loginUser[userLen] = 0;
  update::Init(g.app->settings.autoUpdate);
}

void AppApplyStyle(float dpi) {
  g.dpi = dpi;
  ImGuiStyle& st = ImGui::GetStyle();
  st = ImGuiStyle();
  st.WindowPadding = {S(10), S(8)}; // popups and tooltips; the main windows push zero
  st.WindowBorderSize = 0;
  st.ChildBorderSize = 0;
  st.PopupRounding = S(tk::radius::kMd);
  st.PopupBorderSize = S(1);
  st.WindowRounding = S(tk::radius::kMd);
  st.FrameRounding = S(tk::radius::kSm);
  st.FramePadding = {S(2), S(6)};
  st.ItemSpacing = {0, 0};
  st.ItemInnerSpacing = {S(6), S(4)};
  st.ScrollbarSize = S(9);
  st.ScrollbarRounding = S(8);
  st.DisabledAlpha = 1.0f; // disabling only makes a surface inert while the full player covers it
  const auto c = [](ImU32 color) { return ImGui::ColorConvertU32ToFloat4(color); };
  ImVec4* colors = st.Colors;
  colors[ImGuiCol_WindowBg] = c(theme::kBg);
  colors[ImGuiCol_ChildBg] = {0, 0, 0, 0};
  colors[ImGuiCol_PopupBg] = c(theme::kSurface2);
  colors[ImGuiCol_Border] = c(col::kLine);
  colors[ImGuiCol_Text] = c(col::kInk);
  colors[ImGuiCol_TextDisabled] = c(col::kInkSecondary); // field hints
  colors[ImGuiCol_FrameBg] = {0, 0, 0, 0};
  colors[ImGuiCol_FrameBgHovered] = {0, 0, 0, 0};
  colors[ImGuiCol_FrameBgActive] = {0, 0, 0, 0};
  colors[ImGuiCol_Button] = c(theme::kSurface3);
  colors[ImGuiCol_ButtonHovered] = c(theme::kSurface4);
  colors[ImGuiCol_ButtonActive] = c(theme::kSurface4);
  colors[ImGuiCol_Header] = c(theme::kSurface3);
  colors[ImGuiCol_HeaderHovered] = c(theme::kSurface3);
  colors[ImGuiCol_HeaderActive] = c(theme::kSurface4);
  colors[ImGuiCol_Separator] = c(col::kLineSubtle);
  colors[ImGuiCol_TextSelectedBg] = c(Ink(0.25f));
  colors[ImGuiCol_ModalWindowDimBg] = c(col::kScrim);
  colors[ImGuiCol_ScrollbarBg] = {0, 0, 0, 0};
  colors[ImGuiCol_ScrollbarGrab] = c(Ink(0.16f));
  colors[ImGuiCol_ScrollbarGrabHovered] = c(Ink(0.3f));
  colors[ImGuiCol_ScrollbarGrabActive] = c(Ink(0.45f));
}

void AppFrame(const Fonts& f, float dpi) {
  g.dpi = dpi;
  g.animating = false;
  async::RunReady();
  update::Tick();
  artwork::BeginFrame();

  // Search as you type, debounced: each pause (not each keystroke) makes one request.
  if (g.queryEditedAt >= 0) {
    if (ImGui::GetTime() - g.queryEditedAt > 0.35) {
      catalog::Search(g.query);
      g.searchExpanded = false;
      g.queryEditedAt = -1;
    } else {
      g.animating = true;
    }
  }
  const ImGuiIO& io = ImGui::GetIO();
  // The aurora drifts only while music plays (the loop is drawing then anyway) and never when
  // Windows animations are off.
  if (g.app->player.ShowPlaying() && Motion()) g.auroraPhase = std::fmod(g.auroraPhase + io.DeltaTime / tk::duration::kAurora, 1.0f);

  const Frame fr = Measure(io.DisplaySize.x, io.DisplaySize.y);
  const float W = fr.W, H = fr.H;
  for (RECT& hole : g.chrome.holes) hole = {};
  ImGui::SetNextWindowPos({0, 0});
  ImGui::SetNextWindowSize({W, H});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
  ImGui::Begin("##som", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
               ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav);
  ImGui::PopStyleVar();
  ImDrawList* dl = ImGui::GetWindowDrawList();

  if (!g.loggedIn) {
    LoginScreen(dl, f, {0, 0}, {W, H});
    g.chrome.caption = {0, 0, (LONG)W, (LONG)fr.top};
    WindowControls(dl, W, S(34));
    ImGui::End();
    if (ImGui::IsMouseDragging(ImGuiMouseButton_Left)) g.animating = true;
    return;
  }
  Shortcuts();
  // The full player fades in over the interface, which is then no longer drawn at all.
  const float full = Anim(ImGui::GetID("##fullopen"), g.fullOpen ? 1.0f : 0.0f, 14.0f);
  if (full < 0.999f) {
    ImGui::BeginDisabled(g.fullOpen);
    draw::Aurora(dl, {0, 0}, {W, S(300)}, g.auroraPhase, 1.0f);
    Sidebar(dl, f, fr);
    TopBar(dl, f, fr);
    Transport(dl, f, fr);
    if (fr.panel) NowPanel(dl, f, fr.panelMin, fr.panelMax);
    const float contentRight = fr.panel ? fr.panelMin.x - S(8) : W;
    MainContent(f, {fr.side, fr.top}, {contentRight, H - fr.bar}, fr.panel ? S(16) : S(tk::layout::kGutter) - S(8));
    // Drawers take the panel's place, or the right side when the panel has folded away.
    const ImVec2 drawerMin = fr.panel ? fr.panelMin : ImVec2(W - S(tk::space::k6) - S(360), fr.top + S(20));
    const ImVec2 drawerMax = fr.panel ? fr.panelMax : ImVec2(W - S(tk::space::k6), H - fr.bar - S(tk::space::k6));
    QueueDrawer(f, drawerMin, drawerMax);
    LyricsDrawer(f, drawerMin, drawerMax);
    ImGui::EndDisabled();
  }
  if (!g.fullOpen) SongMenu(f);
  AlbumMenu(f);
  AccountMenu(f);
  SettingsDialog(f, W, H);
  ClearRecentDialog(f, W, H);
  ImGui::End();
  if (full > 0.001f) FullPlayer(f, W, H, full);
  if (g.fullOpen) ErrorToast(f, 0, W, H - S(62));
  else ErrorToast(f, fr.side, fr.panel ? fr.panelMin.x : W, H - fr.bar);
  if (artwork::Animating() || ImGui::IsMouseDragging(ImGuiMouseButton_Left)) g.animating = true;
}

void AppBecameActive() { if (g.app) g.app->BecameActive(); }

void AppOnMediaKey(int cmd) {
  switch (cmd) {
    case APPCOMMAND_MEDIA_PLAY_PAUSE: g.app->player.Toggle(); break;
    case APPCOMMAND_MEDIA_PLAY: if (!g.app->player.ShowPlaying()) g.app->player.Toggle(); break;
    case APPCOMMAND_MEDIA_PAUSE: case APPCOMMAND_MEDIA_STOP: g.app->player.Pause(); break;
    case APPCOMMAND_MEDIA_NEXTTRACK: g.app->player.Next(); break;
    case APPCOMMAND_MEDIA_PREVIOUSTRACK: g.app->player.Previous(); break;
  }
}

void AppShutdown() {
  g.app->SaveSettingsNow();
  update::RunPendingInstaller();
}

void AppClose() {
  catalog::g_catalog = nullptr;
  catalog::g_lyrics = nullptr;
  library::g_library = nullptr;
  g.app.reset();
}

const Chrome& AppChrome() { return g.chrome; }

bool AppFullscreen() { return g.fullscreen; }

int AppIdleWaitMs() {
  if (g.animating || g.seeking || g.fullSeeking) return 0;
  if (g.app->player.ShowPlaying()) return 33; // waveforms, progress and the aurora at ~30 fps
  return 250;
}

} // namespace som
