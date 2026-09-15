// The som interface: title bar, sidebar (search, navigation and now-playing artwork), catalog
// views (Home, Search, Album, Artist, Liked, Recently played), the queue drawer and the transport.
// Immediate mode throughout; every surface is drawn with ImDrawList over invisible hit areas.
#define IMGUI_DEFINE_MATH_OPERATORS
#include "app.h"

#include <shellapi.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <unordered_map>
#include <vector>

#include "imgui.h"

#include "artwork.h"
#include "catalog.h"
#include "draw.h"
#include "library.h"
#include "net.h"
#include "player.h"
#include "settings.h"
#include "theme.h"
#include "util.h"

namespace som {
namespace {

using draw::Icon;
using theme::Ink;
namespace ink = theme::ink;

enum class View { Home, Search, Album, Artist, Liked, Recent };

struct Route {
  View view = View::Home;
  int64_t id = 0;
  bool operator==(const Route&) const = default;
};

struct State {
  HWND hwnd = nullptr;
  Player player;
  Settings settings;
  Chrome chrome;
  Route route;
  std::vector<Route> back, forward;
  bool scrollTop = false;
  char query[128] = "";
  double queryEditedAt = -1;
  bool searchActive = false, focusSearch = false;
  int64_t selected = 0;
  bool topExpanded = false, searchExpanded = false, queueOpen = false;
  bool lyricsOpen = false;
  int64_t lyricsSongId = 0;
  bool lyricsFollow = true;
  double lyricsLastTime = 0;
  int64_t playAlbumWhenLoaded = 0;
  bool openMenu = false;
  Song menuSong;
  float dpi = 1.0f;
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

// --- Formatting --------------------------------------------------------------------------------

std::string Clock(double seconds) {
  const int s = std::max(0, (int)seconds);
  char buf[16];
  snprintf(buf, sizeof buf, "%d:%02d", s / 60, s % 60);
  return buf;
}

const char* Greeting() {
  const time_t now = time(nullptr);
  tm local{};
  localtime_s(&local, &now);
  const int h = local.tm_hour;
  if (h < 5) return "Good night";
  if (h < 12) return "Good morning";
  if (h < 17) return "Good afternoon";
  if (h < 22) return "Good evening";
  return "Good night";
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

std::string Upper(std::string s) {
  for (char& c : s) c = (char)toupper((unsigned char)c);
  return s;
}

// --- Actions -----------------------------------------------------------------------------------

bool IsCurrent(int64_t id) {
  const Song* s = g.player.Current();
  return s && s->id == id;
}
bool Playing() { return g.player.ShowPlaying(); }

void PlayFrom(const std::vector<Song>& songs, int i) {
  if (IsCurrent(songs[i].id) && g.player.Loaded()) g.player.Toggle();
  else g.player.PlayList(songs, i);
}

void PlayAlbum(int64_t id) {
  const AlbumPage& page = catalog::GetAlbum(id);
  if (page.state == Load::Ready && !page.songs.empty()) g.player.PlayList(page.songs, 0);
  else g.playAlbumWhenLoaded = id;
}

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

void OpenUrl(const std::string& url) {
  if (url.rfind("https://", 0) == 0) ShellExecuteW(nullptr, L"open", Widen(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void OpenSongMenu(const Song& song) {
  g.menuSong = song;
  g.openMenu = true;
}

// --- Controls ----------------------------------------------------------------------------------

bool IconButton(ImDrawList* dl, const char* id, Icon icon, ImVec2 center, float box, float iconSize, float alpha, bool on = false, bool enabled = true) {
  const Hit h = HitArea(id, center - ImVec2(box, box) * 0.5f, ImVec2(box, box));
  const float a = !enabled ? 0.18f : on ? 1.0f : alpha + (1.0f - alpha) * h.hover;
  const float scale = !enabled ? 1.0f : h.held ? 0.92f : 1.0f + 0.07f * h.hover; // the site's hover: scale(1.07)
  draw::DrawIcon(dl, icon, center, iconSize * scale, Ink(a));
  if (on) dl->AddCircleFilled(center + ImVec2(0, iconSize * 0.78f), S(1.6f), Ink(0.9f));
  return enabled && h.pressed;
}

float PillWidth(ImFont* font, const char* label) { return S(46) + draw::TextWidth(font, Fs(font), label) + S(20); }

// .cta / .cta-primary from the website: a round pill that inverts on hover.
bool Pill(ImDrawList* dl, const char* id, ImFont* font, ImVec2 pos, const char* label, Icon icon, bool primary) {
  const ImVec2 size{PillWidth(font, label), S(40)};
  const Hit h = HitArea(id, pos, size);
  const float fill = primary ? 1.0f - h.hover : h.hover;
  const ImVec2 max = pos + size;
  const float r = size.y / 2;
  if (fill > 0.001f) dl->AddRectFilled(pos, max, Ink(fill), r);
  dl->AddRect(pos, max, Ink(primary ? 1.0f : 0.4f + 0.6f * h.hover), r, 0, S(1));
  const ImU32 fg = draw::Mix(Ink(1), theme::kOnInk, fill);
  draw::DrawIcon(dl, icon, pos + ImVec2(S(26), size.y / 2), S(15) * (h.held ? 0.94f : 1.0f), fg);
  dl->AddText(font, Fs(font), {pos.x + S(42), pos.y + (size.y - Fs(font)) / 2}, fg, label);
  return h.pressed;
}

// Text that navigates: it brightens and underlines on hover.
bool LinkText(ImDrawList* dl, const char* id, ImFont* font, float size, ImVec2 pos, const std::string& text, float maxWidth, float alpha) {
  const float w = std::min(draw::TextWidth(font, size, text.c_str()), maxWidth);
  const Hit h = HitArea(id, pos, {w, size + S(2)});
  const ImU32 col = Ink(alpha + (1 - alpha) * h.hover);
  draw::TextEllipsis(dl, font, size, pos, col, text.c_str(), maxWidth);
  if (h.hovered) {
    dl->AddLine({pos.x, pos.y + size + S(1)}, {pos.x + w, pos.y + size + S(1)}, col, S(1));
    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
  }
  return h.pressed;
}

// A hairline slider (the website's progress bar). Returns true while dragging; `value` is 0..1.
bool Slider(ImDrawList* dl, const char* id, ImVec2 a, float width, float& value, bool& released) {
  const Hit h = HitArea(id, a - ImVec2(0, S(9)), ImVec2(width, S(18)));
  released = ImGui::IsItemDeactivated();
  if (h.held) value = std::clamp((ImGui::GetMousePos().x - a.x) / width, 0.0f, 1.0f);
  const float grow = Anim(ImGui::GetID((std::string(id) + "#grow").c_str()), (h.hovered || h.held) ? 1.0f : 0.0f);
  const float t = S(2);
  dl->AddRectFilled({a.x, a.y - t / 2}, {a.x + width, a.y + t / 2}, Ink(ink::kTrack), t);
  dl->AddRectFilled({a.x, a.y - t / 2}, {a.x + width * value, a.y + t / 2}, Ink(ink::kStrong), t);
  if (grow > 0.01f) dl->AddCircleFilled({a.x + width * value, a.y}, S(4), Ink(grow), 24);
  return h.held;
}

// Artwork, with som's orbital cover as the placeholder while it loads (or when there is none).
void Art(ImDrawList* dl, const std::string& url, int64_t seed, ImVec2 p, float size, float rounding) {
  float fade = 1.0f;
  const ImTextureID tex = artwork::Get(url, size, &fade);
  if (!tex || fade < 1.0f) draw::Cover(dl, p, size, (int)(seed % 4 + 4) % 4, rounding, -1);
  if (tex) dl->AddImageRounded(tex, p, p + ImVec2(size, size), {0, 0}, {1, 1}, IM_COL32(255, 255, 255, (int)(255 * fade)), rounding);
  dl->AddRect(p, p + ImVec2(size, size), IM_COL32(255, 255, 255, 16), rounding);
}

float ExplicitBadge(ImDrawList* dl, const Fonts& f, ImVec2 pos, float size) {
  dl->AddRectFilled(pos, pos + ImVec2(size, size), Ink(0.2f), S(2.5f));
  const float cap = size * 0.74f;
  const float w = draw::TextWidth(f.caption, cap, "E");
  dl->AddText(f.caption, cap, pos + ImVec2((size - w) / 2, (size - cap) / 2 - S(0.5f)), Ink(0.8f), "E");
  return size;
}

void PlayBadge(ImDrawList* dl, ImVec2 c, float amount, bool pause) {
  if (amount <= 0.01f) return;
  dl->AddCircleFilled(c + ImVec2(0, S(2)), S(20), IM_COL32(0, 0, 0, (int)(110 * amount)), 32);
  dl->AddCircleFilled(c, S(19) * (0.85f + 0.15f * amount), Ink(amount), 32);
  draw::DrawIcon(dl, pause ? Icon::Pause : Icon::Play, c + ImVec2(pause ? 0 : S(1), 0), S(15), draw::WithAlpha(theme::kOnInk, amount));
}

// --- Title bar ---------------------------------------------------------------------------------

void TitleBar(ImDrawList* dl, const Fonts& f, float W, float h) {
  dl->AddLine({0, h - 0.5f}, {W, h - 0.5f}, Ink(ink::kHairline));
  draw::Logo(dl, {S(26), h / 2}, S(18), Ink(0.92f));
  const float ww = draw::TextWidth(f.wordmark, Fs(f.wordmark), "som");
  dl->AddText(f.wordmark, Fs(f.wordmark), {(W - ww) / 2, (h - Fs(f.wordmark)) / 2 - S(1)}, Ink(ink::kMuted), "som");

  const float bw = S(46);
  const float cx = W - 3 * bw;
  const float cap = Fs(f.caption) * 0.9f;
  const char* label = "PREVIEW";
  const float lw = draw::TrackedWidth(f.caption, cap, label, cap * 0.11f);
  draw::TextTracked(dl, f.caption, cap, {cx - S(16) - lw, (h - cap) / 2}, Ink(ink::kFaint), label, cap * 0.11f);

  const bool maximized = IsZoomed(g.hwnd);
  struct Button { const char* id; Icon icon; };
  const Button buttons[] = {{"##min", Icon::WinMinimize}, {"##max", maximized ? Icon::WinRestore : Icon::WinMaximize}, {"##close", Icon::WinClose}};
  for (int i = 0; i < 3; ++i) {
    const ImVec2 p{cx + i * bw, 0};
    const Hit hit = HitArea(buttons[i].id, p, {bw, h});
    if (hit.hover > 0.001f) dl->AddRectFilled(p, p + ImVec2(bw, h), i == 2 ? draw::WithAlpha(theme::Rgb(196, 43, 28), hit.hover) : Ink(0.06f * hit.hover));
    draw::DrawIcon(dl, buttons[i].icon, p + ImVec2(bw / 2, h / 2), std::round(S(10)), Ink(0.62f + 0.38f * hit.hover));
    if (hit.pressed) {
      if (i == 0) ShowWindow(g.hwnd, SW_MINIMIZE);
      else if (i == 1) ShowWindow(g.hwnd, maximized ? SW_RESTORE : SW_MAXIMIZE);
      else PostMessageW(g.hwnd, WM_CLOSE, 0, 0);
    }
  }
  g.chrome.caption = {0, 0, (LONG)W, (LONG)h};
  g.chrome.controls = {(LONG)cx, 0, (LONG)W, (LONG)h};
}

// --- Sidebar -----------------------------------------------------------------------------------

void Sidebar(ImDrawList* dl, const Fonts& f, ImVec2 min, ImVec2 max) {
  dl->AddLine({max.x - 0.5f, min.y}, {max.x - 0.5f, max.y}, Ink(0.045f));
  const float x = min.x + S(14), w = max.x - min.x - S(28);
  float y = min.y + S(18);

  // Search
  const ImVec2 sMin{x, y}, sMax{x + w, y + S(34)};
  const float focus = Anim(ImGui::GetID("##searchfocus"), g.searchActive ? 1.0f : 0.0f);
  dl->AddRectFilled(sMin, sMax, Ink(0.045f + 0.025f * focus), S(9));
  if (focus > 0.01f) dl->AddRect(sMin, sMax, Ink(0.16f * focus), S(9), 0, S(1));
  draw::DrawIcon(dl, Icon::Search, {x + S(18), y + S(17)}, S(15), Ink(ink::kMuted + 0.3f * focus));
  ImGui::SetCursorScreenPos({x + S(32), y + (S(34) - (Fs(f.body) + S(12))) / 2});
  ImGui::SetNextItemWidth(w - S(40));
  if (g.focusSearch) { ImGui::SetKeyboardFocusHere(); g.focusSearch = false; }
  if (ImGui::InputTextWithHint("##search", "Search music", g.query, sizeof g.query)) {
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
  y += S(34 + 20);

  struct Nav { const char* label; Icon icon; View view; };
  const Nav nav[] = {{"Home", Icon::Home, View::Home}, {"Search", Icon::Search, View::Search},
                     {"Liked songs", Icon::Heart, View::Liked}, {"Recently played", Icon::Library, View::Recent}};
  for (const Nav& n : nav) {
    ImGui::PushID(n.label);
    const ImVec2 a{x, y}, b{x + w, y + S(36)};
    const Hit hit = HitArea("##nav", a, b - a);
    const bool on = g.route.view == n.view;
    const float bg = on ? ink::kActive : ink::kHover * hit.hover;
    if (bg > 0.001f) dl->AddRectFilled(a, b, Ink(bg), S(8));
    const float alpha = on ? 1.0f : ink::kSecondary + (1 - ink::kSecondary) * hit.hover;
    draw::DrawIcon(dl, n.icon, {x + S(20), y + S(18)}, S(17), Ink(alpha));
    dl->AddText(f.body, Fs(f.body), {x + S(40), y + (S(36) - Fs(f.body)) / 2}, Ink(alpha), n.label);
    if (hit.pressed) {
      Go({n.view});
      if (n.view == View::Search) g.focusSearch = true;
    }
    ImGui::PopID();
    y += S(38);
  }

  // The demo's artwork-first presentation. Reserve the label and metadata before sizing the cover
  // so the now-playing block stays below navigation at the minimum window height, too.
  const float tile = std::max(S(64), std::min(S(200), max.y - y - S(116)));
  const float tx = min.x + std::floor((max.x - min.x - tile) / 2);
  const float ty = max.y - S(88) - tile;
  const float cap = Fs(f.caption);
  draw::TextTracked(dl, f.caption, cap, {x + S(4), ty - S(24)}, Ink(ink::kMuted), "NOW PLAYING", cap * 0.11f);
  const Song* current = g.player.Current();
  if (current) Art(dl, current->artwork, current->albumId, {tx, ty}, tile, S(5));
  else draw::Cover(dl, {tx, ty}, tile, 0, S(5), -1);

  const float infoY = ty + tile + S(15);
  const float textX = x + S(4), textW = w - S(64);
  if (current) {
    if (LinkText(dl, "##nowtitle", f.medium, Fs(f.medium), {textX, infoY}, current->title, textW, 0.93f) && current->albumId)
      Go({View::Album, current->albumId});
    if (LinkText(dl, "##nowartist", f.detail, Fs(f.detail), {textX, infoY + S(22)}, current->artist, textW, 0.592f) && current->artistId)
      Go({View::Artist, current->artistId});
  } else {
    dl->AddText(f.medium, Fs(f.medium), {textX, infoY}, Ink(0.93f), "Not playing");
    dl->AddText(f.detail, Fs(f.detail), {textX, infoY + S(22)}, Ink(0.592f), "Pick a song to start.");
  }
  draw::Waveform(dl, {x + w - S(50), infoY + S(16)}, S(26), S(2), S(2), 12, Time(), Playing(), Ink(0.75f));
  dl->AddText(f.caption, cap, {textX, max.y - S(21)}, Ink(0.333f), "som preview " SOM_VERSION);
}

// --- Content building blocks -------------------------------------------------------------------

struct Layout { float x, y, w; };

void NavArrows(ImDrawList* dl, Layout& l) {
  const float c = S(15);
  for (int i = 0; i < 2; ++i) {
    const bool enabled = i == 0 ? !g.back.empty() : !g.forward.empty();
    const ImVec2 center{l.x + c + i * S(38), l.y + c};
    dl->AddCircleFilled(center, c, Ink(enabled ? 0.07f : 0.035f), 32);
    if (IconButton(dl, i == 0 ? "##back" : "##forward", i == 0 ? Icon::ChevronLeft : Icon::ChevronRight, center, c * 2, S(16), 0.8f, false, enabled)) {
      if (i == 0) Back(); else Forward();
    }
  }
}

void WelcomeHeading(ImDrawList* dl, const Fonts& f, Layout& l) {
  const std::string greeting = std::string(Greeting()) + ", Guest";
  const ImVec2 pos{l.x, l.y};
  const float size = Fs(f.title);
  const float width = std::min(l.w, draw::TextWidth(f.title, size, greeting.c_str()));
  const int firstVertex = dl->VtxBuffer.Size;
  draw::TextEllipsis(dl, f.title, size, pos, Ink(0.733f), greeting.c_str(), l.w);

  // A soft 120-degree silver highlight, clipped to the glyphs like background-clip: text.
  // Only request animation frames while the heading is visible and the sweep is moving.
  BOOL animations = TRUE;
  SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
  if (animations && dl->VtxBuffer.Size > firstVertex) {
    const float phase = (float)std::fmod(ImGui::GetTime(), 5.0);
    if (phase < 2.5f) {
      g.animating = true;
      const float band = std::max(S(48), width * 0.3f);
      const float center = -band - size + (width + 2 * band + size) * (phase / 2.5f);
      for (int i = firstVertex; i < dl->VtxBuffer.Size; ++i) {
        ImDrawVert& v = dl->VtxBuffer[i];
        const float projected = v.pos.x - pos.x - (v.pos.y - pos.y) * 0.57735f;
        const float t = std::clamp(1.0f - std::fabs(projected - center) / band, 0.0f, 1.0f);
        v.col = Ink(0.733f + 0.267f * t * t * (3.0f - 2.0f * t));
      }
    }
  }
  l.y += size + S(12);
}

void Header(ImDrawList* dl, const Fonts& f, Layout& l, const char* title, const char* subtitle, bool welcome = false) {
  NavArrows(dl, l);
  if (!welcome) {
    const char* greeting = Greeting();
    const float gw = draw::TextWidth(f.detail, Fs(f.detail), greeting);
    dl->AddText(f.detail, Fs(f.detail), {l.x + l.w - gw - S(24), l.y + (S(30) - Fs(f.detail)) / 2}, Ink(0.6f), greeting);
    draw::DrawIcon(dl, Icon::Asterisk, {l.x + l.w - S(7), l.y + S(15)}, S(13), Ink(ink::kMuted));
  }
  l.y += S(50);
  if (welcome) WelcomeHeading(dl, f, l);
  if (title) {
    ImFont* titleFont = welcome ? f.heading : f.title;
    draw::TextEllipsis(dl, titleFont, Fs(titleFont), {l.x, l.y}, Ink(1), title, l.w);
    l.y += Fs(titleFont) + S(6);
  }
  if (subtitle) {
    dl->AddText(f.body, Fs(f.body), {l.x, l.y}, Ink(ink::kSecondary), subtitle);
    l.y += Fs(f.body) + S(4);
  }
  l.y += S(24);
}

// A section heading; returns true when its right-hand link was pressed.
bool SectionTitle(ImDrawList* dl, const Fonts& f, Layout& l, const char* title, const char* subtitle, const char* link) {
  dl->AddText(f.heading, Fs(f.heading), {l.x, l.y}, Ink(1), title);
  bool pressed = false;
  if (link) {
    const float lw = draw::TextWidth(f.detail, Fs(f.detail), link);
    ImGui::PushID(title);
    pressed = LinkText(dl, "##sectionlink", f.detail, Fs(f.detail), {l.x + l.w - lw, l.y + Fs(f.heading) - Fs(f.detail) - S(2)}, link, lw, ink::kMuted);
    ImGui::PopID();
  }
  l.y += Fs(f.heading) + S(6);
  if (subtitle) {
    dl->AddText(f.detail, Fs(f.detail), {l.x, l.y}, Ink(ink::kFaint), subtitle);
    l.y += Fs(f.detail) + S(4);
  }
  l.y += S(12);
  return pressed;
}

void Skeleton(ImDrawList* dl, Layout& l, int rows) {
  g.animating = true;
  const float pulse = 0.035f + 0.02f * (0.5f + 0.5f * std::sin(Time() * 3.0f));
  for (int i = 0; i < rows; ++i) {
    dl->AddRectFilled({l.x + S(44), l.y + S(9)}, {l.x + S(84), l.y + S(49)}, Ink(pulse), S(5));
    dl->AddRectFilled({l.x + S(98), l.y + S(14)}, {l.x + S(98) + l.w * (0.22f + 0.07f * (i % 3)), l.y + S(24)}, Ink(pulse), S(4));
    dl->AddRectFilled({l.x + S(98), l.y + S(32)}, {l.x + S(98) + l.w * (0.12f + 0.05f * (i % 2)), l.y + S(40)}, Ink(pulse * 0.8f), S(4));
    l.y += S(60);
  }
}

// A quiet failure message with a retry button. Returns true when retry was pressed.
bool ErrorBlock(ImDrawList* dl, const Fonts& f, Layout& l, const char* message) {
  dl->AddText(f.body, Fs(f.body), {l.x, l.y}, Ink(0.8f), message);
  l.y += Fs(f.body) + S(4);
  dl->AddText(f.detail, Fs(f.detail), {l.x, l.y}, Ink(ink::kFaint), "Check your connection, then try again.");
  l.y += Fs(f.detail) + S(14);
  ImGui::PushID(message);
  const bool retry = Pill(dl, "##retry", f.medium, {l.x, l.y}, "Try again", Icon::Repeat, false);
  ImGui::PopID();
  l.y += S(64);
  return retry;
}

void EmptyState(ImDrawList* dl, const Fonts& f, Layout& l, Icon icon, const char* title, const char* body) {
  l.y += S(40);
  const float cx = l.x + l.w / 2;
  draw::DrawIcon(dl, icon, {cx, l.y + S(20)}, S(40), Ink(0.22f));
  l.y += S(60);
  const float tw = draw::TextWidth(f.heading, Fs(f.heading), title);
  dl->AddText(f.heading, Fs(f.heading), {cx - tw / 2, l.y}, Ink(0.9f), title);
  l.y += Fs(f.heading) + S(8);
  const float bw = draw::TextWidth(f.body, Fs(f.body), body);
  dl->AddText(f.body, Fs(f.body), {cx - bw / 2, l.y}, Ink(ink::kSecondary), body);
  l.y += Fs(f.body) + S(40);
}

struct TableOptions {
  bool art = true;
  bool album = true;
  bool trackNumbers = false;
  size_t limit = 1000;
};

// Song rows: # / title & artist / album / like / time. Double-click (or the number) plays from
// that row with the rest of the list queued; right-click opens the song menu.
void SongTable(ImDrawList* dl, const Fonts& f, Layout& l, const char* id, const std::vector<Song>& songs, const TableOptions& o) {
  ImGui::PushID(id);
  const float cap = Fs(f.caption);
  const bool wideAlbum = o.album && l.w >= S(600);
  const float colAlbum = l.x + l.w * 0.55f;
  const float colLike = l.x + l.w - S(92);
  draw::TextTracked(dl, f.caption, cap, {l.x + S(16), l.y}, Ink(ink::kGhost), "#", 0);
  draw::TextTracked(dl, f.caption, cap, {l.x + (o.art ? S(98) : S(56)), l.y}, Ink(ink::kGhost), "TITLE", cap * 0.11f);
  if (wideAlbum) draw::TextTracked(dl, f.caption, cap, {colAlbum, l.y}, Ink(ink::kGhost), "ALBUM", cap * 0.11f);
  const float timeLabelW = draw::TrackedWidth(f.caption, cap, "TIME", cap * 0.11f);
  draw::TextTracked(dl, f.caption, cap, {l.x + l.w - S(16) - timeLabelW, l.y}, Ink(ink::kGhost), "TIME", cap * 0.11f);
  l.y += cap + S(10);
  dl->AddLine({l.x, l.y}, {l.x + l.w, l.y}, Ink(ink::kHairline));
  l.y += S(8);

  const float rowH = o.art ? S(58) : S(50);
  const size_t count = std::min(songs.size(), o.limit);
  for (size_t i = 0; i < count; ++i) {
    const Song& s = songs[i];
    if (o.trackNumbers && s.discCount > 1 && (i == 0 || songs[i - 1].discNumber != s.discNumber)) {
      char disc[16];
      snprintf(disc, sizeof disc, "DISC %d", s.discNumber);
      draw::TextTracked(dl, f.caption, cap, {l.x + S(16), l.y + S(12)}, Ink(ink::kFaint), disc, cap * 0.11f);
      l.y += S(34);
    }
    ImGui::PushID((int)i);
    const ImVec2 a{l.x, l.y}, b{l.x + l.w, l.y + rowH};
    const Hit row = HitArea("##row", a, b - a, true);
    const bool current = IsCurrent(s.id);
    const float bg = g.selected == s.id ? ink::kActive : ink::kHover * row.hover;
    if (bg > 0.001f) dl->AddRectFilled(a, b, Ink(bg), S(8));

    // Number, a play glyph on hover, or live bars for the song that is playing.
    const ImVec2 numC{l.x + S(20), l.y + rowH / 2};
    if (current && Playing() && row.hover < 0.5f) {
      draw::Waveform(dl, numC - ImVec2(S(7), 0), S(14), S(2), S(2), 4, Time(), true, Ink(0.9f));
    } else if (row.hover >= 0.5f) {
      draw::DrawIcon(dl, current && Playing() ? Icon::Pause : Icon::Play, numC, S(14), Ink(1));
    } else {
      char n[8];
      snprintf(n, sizeof n, "%d", o.trackNumbers && s.trackNumber ? s.trackNumber : (int)i + 1);
      const float nw = draw::TextWidth(f.body, Fs(f.body), n);
      dl->AddText(f.body, Fs(f.body), numC - ImVec2(nw / 2, Fs(f.body) / 2), Ink(current ? 1.0f : ink::kMuted), n);
    }

    if (o.art) Art(dl, s.artwork, s.albumId, {l.x + S(44), l.y + S(9)}, S(40), S(5));
    const float textX = l.x + (o.art ? S(98) : S(56));
    const float textW = (wideAlbum ? colAlbum : colLike) - textX - S(16);
    const float titleTop = l.y + (o.art ? S(12) : S(8));
    ImFont* titleFont = current ? f.medium : f.body;
    const float badge = s.explicit_ ? S(19) : 0;
    const float titleW = std::min(draw::TextWidth(titleFont, Fs(f.body), s.title.c_str()), textW - badge);
    draw::TextEllipsis(dl, titleFont, Fs(f.body), {textX, titleTop}, Ink(current ? 1.0f : 0.93f), s.title.c_str(), textW - badge);
    if (s.explicit_) ExplicitBadge(dl, f, {textX + titleW + S(6), titleTop + S(1)}, S(13));
    if (LinkText(dl, "##artist", f.detail, Fs(f.detail), {textX, titleTop + S(20)}, s.artist, textW, ink::kSecondary) && s.artistId)
      Go({View::Artist, s.artistId});
    if (wideAlbum && LinkText(dl, "##album", f.detail, Fs(f.detail), {colAlbum, l.y + (rowH - Fs(f.detail)) / 2}, AlbumTitle(s.album), colLike - colAlbum - S(16), ink::kSecondary) && s.albumId)
      Go({View::Album, s.albumId});

    const bool liked = library::IsLiked(s.id);
    if (liked || row.hover > 0.01f) {
      const ImVec2 hc{colLike + S(20), l.y + rowH / 2};
      const Hit heart = HitArea("##like", hc - ImVec2(S(16), S(16)), {S(32), S(32)});
      const float alpha = liked ? 1.0f : (0.45f + 0.55f * heart.hover) * row.hover;
      draw::DrawIcon(dl, liked ? Icon::HeartFilled : Icon::Heart, hc, S(17) * (heart.held ? 0.9f : 1.0f), Ink(alpha));
      if (heart.pressed) library::ToggleLike(s);
    }
    const std::string time = Clock(s.durationMs / 1000.0);
    const float tw = draw::TextWidth(f.detail, Fs(f.detail), time.c_str());
    dl->AddText(f.detail, Fs(f.detail), {l.x + l.w - S(16) - tw, l.y + (rowH - Fs(f.detail)) / 2}, Ink(ink::kMuted), time.c_str());

    if (row.pressed) {
      g.selected = s.id;
      if (ImGui::GetMousePos().x < l.x + S(40)) PlayFrom(songs, (int)i);
    }
    if (row.doubleClicked) g.player.PlayList(songs, (int)i);
    if (row.rightClicked) OpenSongMenu(s);
    ImGui::PopID();
    l.y += rowH + S(2);
  }
  ImGui::PopID();
}

// Album cards; a card opens the album, its play badge plays it.
void AlbumGrid(ImDrawList* dl, const Fonts& f, Layout& l, const char* id, const std::vector<Album>& albums) {
  if (albums.empty()) return;
  ImGui::PushID(id);
  const float gap = S(22);
  const int cols = std::max(2, (int)((l.w + gap) / (S(176) + gap)));
  const float tile = (l.w - gap * (cols - 1)) / cols;
  const float rowH = tile + S(54);
  for (size_t i = 0; i < albums.size(); ++i) {
    const Album& a = albums[i];
    ImGui::PushID((int)i);
    const ImVec2 p{l.x + (i % cols) * (tile + gap), l.y + (i / cols) * (rowH + gap)};
    const Hit card = HitArea("##card", p, {tile, rowH}, true);
    const float lift = S(4) * card.hover;
    const ImVec2 cp = p - ImVec2(0, lift);
    if (card.hover > 0.01f) dl->AddRectFilled(cp + ImVec2(S(6), S(14)), cp + ImVec2(tile - S(6), tile + S(10)), IM_COL32(0, 0, 0, (int)(150 * card.hover)), S(12));
    Art(dl, a.artwork, a.id, cp, tile, S(8));
    const ImVec2 badgeC = cp + ImVec2(tile - S(28), tile - S(28));
    const Hit badge = HitArea("##play", badgeC - ImVec2(S(20), S(20)), {S(40), S(40)});
    const bool current = Playing() && g.player.Current() && g.player.Current()->albumId == a.id;
    PlayBadge(dl, badgeC, std::max(current ? 1.0f : 0.0f, std::max(card.hover, badge.hover)), current);
    const char* kind;
    const std::string title = AlbumTitle(a.title, &kind);
    draw::TextEllipsis(dl, f.medium, Fs(f.medium), {p.x, p.y + tile + S(12)}, Ink(0.95f), title.c_str(), tile);
    const std::string sub = a.artist + (a.releaseDate.empty() ? "" : " \xC2\xB7 " + Year(a.releaseDate));
    draw::TextEllipsis(dl, f.detail, Fs(f.detail), {p.x, p.y + tile + S(32)}, Ink(ink::kSecondary), sub.c_str(), tile);
    if (badge.pressed) {
      if (current) g.player.Toggle();
      else PlayAlbum(a.id);
    } else if (card.pressed) {
      Go({View::Album, a.id});
    }
    ImGui::PopID();
  }
  const int rows = ((int)albums.size() + cols - 1) / cols;
  l.y += rows * rowH + (rows - 1) * gap + S(36);
  ImGui::PopID();
}

// One row of song cards (recently played).
void SongShelf(ImDrawList* dl, const Fonts& f, Layout& l, const char* id, const std::vector<Song>& songs) {
  if (songs.empty()) return;
  ImGui::PushID(id);
  const float gap = S(20);
  const int cols = std::max(2, (int)((l.w + gap) / (S(156) + gap)));
  const float tile = (l.w - gap * (cols - 1)) / cols;
  const int count = std::min(cols, (int)songs.size());
  for (int i = 0; i < count; ++i) {
    const Song& s = songs[i];
    ImGui::PushID(i);
    const ImVec2 p{l.x + i * (tile + gap), l.y};
    const Hit card = HitArea("##card", p, {tile, tile + S(50)});
    const ImVec2 cp = p - ImVec2(0, S(4) * card.hover);
    Art(dl, s.artwork, s.albumId, cp, tile, S(8));
    const bool current = IsCurrent(s.id) && Playing();
    PlayBadge(dl, cp + ImVec2(tile - S(28), tile - S(28)), current ? 1.0f : card.hover, current);
    draw::TextEllipsis(dl, f.medium, Fs(f.medium), {p.x, p.y + tile + S(12)}, Ink(0.95f), s.title.c_str(), tile);
    draw::TextEllipsis(dl, f.detail, Fs(f.detail), {p.x, p.y + tile + S(31)}, Ink(ink::kSecondary), s.artist.c_str(), tile);
    if (card.pressed) PlayFrom(songs, i);
    if (card.rightClicked) OpenSongMenu(s);
    ImGui::PopID();
  }
  l.y += tile + S(50) + S(36);
  ImGui::PopID();
}

void ArtistChips(ImDrawList* dl, const Fonts& f, Layout& l, const std::vector<ArtistRef>& artists) {
  ImGui::PushID("artists");
  float x = l.x;
  const float h = S(40);
  for (size_t i = 0; i < artists.size(); ++i) {
    const ArtistRef& a = artists[i];
    const float w = draw::TextWidth(f.medium, Fs(f.medium), a.name.c_str()) + S(62);
    if (x + w > l.x + l.w && x > l.x) { x = l.x; l.y += h + S(10); }
    ImGui::PushID((int)i);
    const Hit hit = HitArea("##chip", {x, l.y}, {w, h});
    dl->AddRectFilled({x, l.y}, {x + w, l.y + h}, Ink(0.05f + 0.04f * hit.hover), h / 2);
    const ImVec2 c{x + S(21), l.y + h / 2};
    dl->AddCircleFilled(c, S(13), theme::kSurface2, 24);
    char initial[2] = {a.name.empty() ? '?' : (char)toupper((unsigned char)a.name[0]), 0};
    const float iw = draw::TextWidth(f.caption, Fs(f.caption), initial);
    dl->AddText(f.caption, Fs(f.caption), c - ImVec2(iw / 2, Fs(f.caption) / 2), Ink(0.75f), initial);
    dl->AddText(f.medium, Fs(f.medium), {x + S(42), l.y + (h - Fs(f.medium)) / 2}, Ink(0.92f), a.name.c_str());
    if (hit.pressed) Go({View::Artist, a.id});
    ImGui::PopID();
    x += w + S(10);
  }
  l.y += h + S(36);
  ImGui::PopID();
}

// --- Views -------------------------------------------------------------------------------------

void HomeView(ImDrawList* dl, const Fonts& f, Layout& l) {
  Header(dl, f, l, nullptr, nullptr, true);

  const std::vector<Song> recent = library::Recent();
  if (!recent.empty()) {
    if (SectionTitle(dl, f, l, "Recently played", nullptr, "See all")) Go({View::Recent});
    SongShelf(dl, f, l, "recent", recent);
  }
  std::vector<Album> recentAlbums = library::RecentAlbums();
  if (!recentAlbums.empty()) {
    if (SectionTitle(dl, f, l, "Recently played albums", nullptr, "See all")) Go({View::Recent});
    const int cols = std::max(2, (int)((l.w + S(22)) / S(198)));
    if (recentAlbums.size() > (size_t)cols) recentAlbums.resize(cols);
    AlbumGrid(dl, f, l, "recentalbums", recentAlbums);
  }

  const Charts& top = catalog::GetTop();
  const std::string where = "Most played in " + catalog::CountryName() + " on Apple Music";
  const bool canExpand = top.songsState == Load::Ready && top.songs.size() > 10;
  if (SectionTitle(dl, f, l, "Top songs", where.c_str(), canExpand ? (g.topExpanded ? "Show less" : "Show all") : nullptr))
    g.topExpanded = !g.topExpanded;
  if (top.songsState == Load::Failed) {
    if (ErrorBlock(dl, f, l, "The charts didn't load.")) catalog::RetryTop();
  } else if (top.songsState != Load::Ready) {
    Skeleton(dl, l, 6);
  } else {
    const std::vector<Song> songs = top.songs;
    SongTable(dl, f, l, "topsongs", songs, {.limit = g.topExpanded ? (size_t)25 : (size_t)10});
  }
  l.y += S(30);

  SectionTitle(dl, f, l, "Top albums", where.c_str(), nullptr);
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
  dl->AddRectFilled(a, b, draw::Mix(theme::kSurface, theme::kSurface2, card.hover), S(14));
  dl->AddRect(a, b, Ink(ink::kBorder), S(14), 0, S(1));
  Art(dl, s.artwork, s.albumId, a + ImVec2(pad, pad), art, S(6));
  const float tx = a.x + pad + art + S(22);
  const float playW = PillWidth(f.medium, "Play");
  const float tw = b.x - tx - playW - S(40);
  const float cap = Fs(f.caption);
  draw::TextTracked(dl, f.caption, cap, {tx, a.y + pad + S(4)}, Ink(ink::kFaint), "TOP RESULT", cap * 0.11f);
  draw::TextEllipsis(dl, f.heading, Fs(f.heading), {tx, a.y + pad + S(22)}, Ink(1), s.title.c_str(), tw);
  if (LinkText(dl, "##topartist", f.body, Fs(f.body), {tx, a.y + pad + S(52)}, s.artist, tw, 0.66f) && s.artistId) Go({View::Artist, s.artistId});
  if (LinkText(dl, "##topalbum", f.detail, Fs(f.detail), {tx, a.y + pad + S(74)}, AlbumTitle(s.album), tw, ink::kFaint) && s.albumId) Go({View::Album, s.albumId});
  const bool current = IsCurrent(s.id) && Playing();
  if (Pill(dl, "##topplay", f.medium, {b.x - pad - playW, a.y + (h - S(40)) / 2}, current ? "Pause" : "Play", current ? Icon::Pause : Icon::Play, true))
    PlayFrom(songs, 0);
  if (card.rightClicked) OpenSongMenu(s);
  l.y += h + S(32);
}

void SearchView(ImDrawList* dl, const Fonts& f, Layout& l) {
  const SearchPage& r = catalog::GetSearch();
  std::string q = g.query;
  while (!q.empty() && q.back() == ' ') q.pop_back();
  if (q.size() < 2) {
    Header(dl, f, l, "Search", nullptr);
    EmptyState(dl, f, l, Icon::Search, "Find any song", "Search songs, albums and artists from the Apple Music catalog.");
    return;
  }
  const std::string sub = "Results for \xE2\x80\x9C" + q + "\xE2\x80\x9D";
  Header(dl, f, l, "Search", sub.c_str());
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
    if (SectionTitle(dl, f, l, "Songs", nullptr, more ? (g.searchExpanded ? "Show less" : "Show all") : nullptr)) g.searchExpanded = !g.searchExpanded;
    SongTable(dl, f, l, "searchsongs", songs, {.limit = g.searchExpanded ? (size_t)25 : (size_t)6});
    l.y += S(30);
  }
  if (!r.artists.empty()) {
    SectionTitle(dl, f, l, "Artists", nullptr, nullptr);
    const std::vector<ArtistRef> artists = r.artists;
    ArtistChips(dl, f, l, artists);
  }
  if (!r.albums.empty()) {
    SectionTitle(dl, f, l, "Albums", nullptr, nullptr);
    const std::vector<Album> albums = r.albums;
    AlbumGrid(dl, f, l, "searchalbums", albums);
  }
}

void AlbumView(ImDrawList* dl, const Fonts& f, Layout& l, int64_t id) {
  Header(dl, f, l, nullptr, nullptr);
  const AlbumPage& page = catalog::GetAlbum(id);
  if (page.state == Load::Failed) {
    if (ErrorBlock(dl, f, l, "This album didn't load.")) catalog::RetryAlbum(id);
    return;
  }
  if (page.state != Load::Ready) { Skeleton(dl, l, 8); return; }
  const Album a = page.album;
  const std::vector<Song> songs = page.songs;

  const float art = std::min(S(240), l.w * 0.34f);
  Art(dl, a.artwork, a.id, {l.x, l.y}, art, S(10));
  const float tx = l.x + art + S(32), tw = l.x + l.w - tx;
  const char* kind;
  const std::string title = AlbumTitle(a.title, &kind);
  const float block = S(12) + S(12) + Fs(f.title) + S(10) + Fs(f.heading) + S(10) + Fs(f.detail) + S(24) + S(40);
  float y = l.y + std::max(0.0f, art - block);
  const float cap = Fs(f.caption);
  draw::TextTracked(dl, f.caption, cap, {tx, y}, Ink(ink::kFaint), Upper(kind).c_str(), cap * 0.11f);
  y += cap + S(12);
  draw::TextEllipsis(dl, f.title, Fs(f.title), {tx, y}, Ink(1), title.c_str(), tw);
  y += Fs(f.title) + S(10);
  if (LinkText(dl, "##albumartist", f.heading, Fs(f.heading) * 0.85f, {tx, y}, a.artist, tw, 0.8f) && a.artistId) Go({View::Artist, a.artistId});
  y += Fs(f.heading) + S(10);
  std::string meta = a.genre;
  if (!a.releaseDate.empty()) meta += (meta.empty() ? "" : " \xC2\xB7 ") + Year(a.releaseDate);
  dl->AddText(f.detail, Fs(f.detail), {tx, y}, Ink(ink::kSecondary), meta.c_str());
  if (a.explicit_) ExplicitBadge(dl, f, {tx + draw::TextWidth(f.detail, Fs(f.detail), meta.c_str()) + S(8), y}, S(13));
  y += Fs(f.detail) + S(24);
  const bool current = Playing() && g.player.Current() && g.player.Current()->albumId == a.id;
  if (Pill(dl, "##albumplay", f.medium, {tx, y}, current ? "Pause" : "Play", current ? Icon::Pause : Icon::Play, true)) {
    if (current) g.player.Toggle();
    else if (!songs.empty()) g.player.PlayList(songs, 0);
  }
  const float sx = tx + PillWidth(f.medium, current ? "Pause" : "Play") + S(10);
  if (Pill(dl, "##albumshuffle", f.medium, {sx, y}, "Shuffle", Icon::Shuffle, false) && !songs.empty())
    g.player.PlayList(songs, rand() % (int)songs.size(), true);
  if (!a.viewUrl.empty()) {
    const float lx = sx + PillWidth(f.medium, "Shuffle") + S(18);
    if (lx + S(120) < l.x + l.w && LinkText(dl, "##albumlink", f.detail, Fs(f.detail), {lx, y + (S(40) - Fs(f.detail)) / 2}, "Apple Music \xE2\x86\x97", S(120), ink::kMuted))
      OpenUrl(a.viewUrl);
  }
  l.y += art + S(36);

  SongTable(dl, f, l, "albumsongs", songs, {.art = false, .album = false, .trackNumbers = true});

  int totalMs = 0;
  for (const Song& s : songs) totalMs += s.durationMs;
  const int minutes = (totalMs + 30000) / 60000;
  char summary[64];
  snprintf(summary, sizeof summary, "%d %s, %d %s", (int)songs.size(), songs.size() == 1 ? "song" : "songs", minutes, minutes == 1 ? "minute" : "minutes");
  l.y += S(18);
  dl->AddText(f.detail, Fs(f.detail), {l.x, l.y}, Ink(ink::kSecondary), LongDate(a.releaseDate).c_str());
  l.y += Fs(f.detail) + S(4);
  dl->AddText(f.detail, Fs(f.detail), {l.x, l.y}, Ink(ink::kSecondary), summary);
  l.y += Fs(f.detail) + S(4);
  if (!a.copyright.empty()) {
    draw::TextEllipsis(dl, f.detail, Fs(f.detail), {l.x, l.y}, Ink(ink::kFaint), a.copyright.c_str(), l.w);
    l.y += Fs(f.detail) + S(4);
  }
}

void ArtistView(ImDrawList* dl, const Fonts& f, Layout& l, int64_t id) {
  Header(dl, f, l, nullptr, nullptr);
  const ArtistPage& page = catalog::GetArtist(id);
  if (page.state == Load::Failed) {
    if (ErrorBlock(dl, f, l, "This artist didn't load.")) catalog::RetryArtist(id);
    return;
  }
  if (page.state != Load::Ready) { Skeleton(dl, l, 6); return; }
  const ArtistPage p = page;

  // Build a wide artist banner from their releases; no artist-photo API is required.
  const float bannerH = S(210);
  const ImVec2 bannerMin{l.x, l.y}, bannerMax{l.x + l.w, l.y + bannerH};
  dl->AddRectFilled(bannerMin, bannerMax, theme::kSurface2, S(12));
  dl->PushClipRect(bannerMin, bannerMax, true);
  const int covers = std::min(4, (int)p.albums.size());
  for (int i = 0; i < covers; ++i) {
    const float tileW = l.w / covers;
    const float side = std::max(tileW, bannerH);
    float fade = 0;
    if (const ImTextureID texture = artwork::Get(p.albums[i].artwork, side, &fade)) {
      const ImVec2 uv{(1 - tileW / side) / 2, (1 - bannerH / side) / 2};
      dl->AddImage(texture, {l.x + i * tileW, l.y}, {l.x + (i + 1) * tileW, l.y + bannerH},
                   uv, {1 - uv.x, 1 - uv.y}, Ink(fade));
    }
  }
  dl->AddRectFilledMultiColor(bannerMin, bannerMax, IM_COL32(5, 5, 5, 50), IM_COL32(5, 5, 5, 50),
                             IM_COL32(5, 5, 5, 245), IM_COL32(5, 5, 5, 245));
  dl->PopClipRect();
  l.y += bannerH - S(36);

  // Keep the monogram and identity legible over the banner's dark lower edge.
  const float r = S(62);
  const ImVec2 c{l.x + r, l.y + r};
  dl->AddCircleFilled(c, r, theme::kSurface2, 64);
  dl->AddCircle(c, r, Ink(ink::kBorder), 64, S(1));
  const char initial[2] = {p.artist.name.empty() ? '?' : (char)toupper((unsigned char)p.artist.name[0]), 0};
  const float big = Fs(f.title) * 1.5f;
  const float iw = draw::TextWidth(f.title, big, initial);
  dl->AddText(f.title, big, c - ImVec2(iw / 2, big / 2), Ink(0.8f), initial);

  const float tx = l.x + 2 * r + S(30), tw = l.x + l.w - tx;
  float y = l.y + S(6);
  const float cap = Fs(f.caption);
  draw::TextTracked(dl, f.caption, cap, {tx, y}, Ink(ink::kFaint), "ARTIST", cap * 0.11f);
  y += cap + S(10);
  draw::TextEllipsis(dl, f.title, Fs(f.title), {tx, y}, Ink(1), p.artist.name.c_str(), tw);
  y += Fs(f.title) + S(6);
  if (!p.artist.genre.empty()) dl->AddText(f.detail, Fs(f.detail), {tx, y}, Ink(ink::kSecondary), p.artist.genre.c_str());
  y += Fs(f.detail) + S(16);
  if (!p.songs.empty() && Pill(dl, "##artistplay", f.medium, {tx, y}, "Play", Icon::Play, true)) g.player.PlayList(p.songs, 0);
  if (!p.viewUrl.empty()) {
    const float lx = tx + (p.songs.empty() ? 0 : PillWidth(f.medium, "Play") + S(18));
    if (LinkText(dl, "##artistlink", f.detail, Fs(f.detail), {lx, y + (S(40) - Fs(f.detail)) / 2}, "Apple Music \xE2\x86\x97", S(120), ink::kMuted))
      OpenUrl(p.viewUrl);
  }
  l.y += 2 * r + S(40);

  if (!p.songs.empty()) {
    SectionTitle(dl, f, l, "Top songs", nullptr, nullptr);
    SongTable(dl, f, l, "artistsongs", p.songs, {});
    l.y += S(30);
  }
  std::vector<Album> albums, singles;
  for (const Album& a : p.albums) {
    const char* kind;
    AlbumTitle(a.title, &kind);
    (strcmp(kind, "Album") == 0 ? albums : singles).push_back(a);
  }
  if (!albums.empty()) {
    SectionTitle(dl, f, l, "Albums", nullptr, nullptr);
    AlbumGrid(dl, f, l, "artistalbums", albums);
  }
  if (!singles.empty()) {
    SectionTitle(dl, f, l, "Singles & EPs", nullptr, nullptr);
    AlbumGrid(dl, f, l, "artistsingles", singles);
  }
}

void CollectionView(ImDrawList* dl, const Fonts& f, Layout& l, const char* title, const std::vector<Song>& songs,
                    const char* emptyTitle, const char* emptyBody) {
  char sub[32];
  snprintf(sub, sizeof sub, "%d %s", (int)songs.size(), songs.size() == 1 ? "song" : "songs");
  Header(dl, f, l, title, songs.empty() ? nullptr : sub);
  if (songs.empty()) {
    EmptyState(dl, f, l, Icon::Heart, emptyTitle, emptyBody);
    return;
  }
  if (Pill(dl, "##collectionplay", f.medium, {l.x, l.y}, "Play", Icon::Play, true)) g.player.PlayList(songs, 0);
  if (Pill(dl, "##collectionshuffle", f.medium, {l.x + PillWidth(f.medium, "Play") + S(10), l.y}, "Shuffle", Icon::Shuffle, false))
    g.player.PlayList(songs, rand() % (int)songs.size(), true);
  l.y += S(64);
  SongTable(dl, f, l, title, songs, {});
}

void MainContent(const Fonts& f, ImVec2 min, ImVec2 max) {
  ImGui::SetCursorScreenPos(min);
  ImGui::BeginChild("##main", max - min, ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
  if (g.scrollTop) { ImGui::SetScrollY(0); g.scrollTop = false; }
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float pad = S(40);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  Layout l{origin.x + pad, origin.y + S(22), ImGui::GetContentRegionAvail().x - 2 * pad};

  switch (g.route.view) {
    case View::Home: HomeView(dl, f, l); break;
    case View::Search: SearchView(dl, f, l); break;
    case View::Album: AlbumView(dl, f, l, g.route.id); break;
    case View::Artist: ArtistView(dl, f, l, g.route.id); break;
    case View::Liked: {
      const std::vector<Song> liked = library::Liked();
      CollectionView(dl, f, l, "Liked songs", liked, "No liked songs yet", "Tap the heart on any song to keep it here.");
      break;
    }
    case View::Recent: {
      const std::vector<Song> recent = library::Recent();
      CollectionView(dl, f, l, "Recently played", recent, "Nothing played yet", "Songs you listen to show up here.");
      const std::vector<Album> albums = library::RecentAlbums();
      if (!albums.empty()) {
        l.y += S(32);
        SectionTitle(dl, f, l, "Recently played albums", nullptr, nullptr);
        AlbumGrid(dl, f, l, "recentalbums", albums);
      }
      break;
    }
  }

  ImGui::SetCursorScreenPos({origin.x, l.y});
  ImGui::Dummy({1, S(32)});
  ImGui::EndChild();
}

// --- Queue drawer ------------------------------------------------------------------------------

void KaraokeLyrics(const Fonts& f, const LyricsPage& lyrics, float width, bool motion) {
  const double now = g.player.DisplayTime();
  const int active = catalog::ActiveLyricLine(lyrics.lines, now);
  const float viewport = ImGui::GetWindowHeight();
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float textWidth = std::max(S(1), width - S(36));
  const float size = Fs(f.heading);
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  if (ImGui::IsWindowHovered() && (ImGui::GetIO().MouseWheel != 0 ||
      (ImGui::IsMouseDown(ImGuiMouseButton_Left) && mouse.x > ImGui::GetWindowPos().x + width)))
    g.lyricsFollow = false;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  float y = viewport * 0.3f, target = 0;
  for (int i = 0; i < (int)lyrics.lines.size(); ++i) {
    const LyricLine& line = lyrics.lines[i];
    const char* text = line.text.empty() ? "\xE2\x80\xA2 \xE2\x80\xA2 \xE2\x80\xA2" : line.text.c_str();
    const ImVec2 measured = f.heading->CalcTextSizeA(size, FLT_MAX, textWidth, text);
    const float height = measured.y + S(32);
    const ImVec2 pos{origin.x, origin.y + y};
    const bool current = i == active;
    if (current) target = y + height / 2 - viewport * 0.38f;
    if (ImGui::IsRectVisible(pos, {pos.x + width, pos.y + height})) {
      ImGui::PushID(i);
      ImGui::SetCursorScreenPos(pos);
      if (ImGui::InvisibleButton("##lyricline", {width, height}, ImGuiButtonFlags_EnableNav) && g.player.Loaded()) {
        g.player.Seek(line.time);
        g.lyricsFollow = true;
      }
      const bool hovered = ImGui::IsItemHovered();
      if (hovered && g.player.Loaded()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
      if (current || hovered) {
        dl->AddRectFilled(pos, pos + ImVec2(width, height - S(6)), Ink(current ? 0.07f : 0.035f), S(12));
        if (current) {
          dl->AddRect(pos, pos + ImVec2(width, height - S(6)), Ink(0.10f), S(12));
          dl->AddRectFilled(pos + ImVec2(S(4), S(17)), pos + ImVec2(S(6), height - S(23)), Ink(0.8f), S(1));
        }
      }
      const ImVec2 textPos = pos + ImVec2(S(18), S(13));
      const int first = dl->VtxBuffer.Size;
      dl->AddText(f.heading, size, textPos, Ink(current ? 1.0f : hovered ? 0.7f : 0.42f), text, nullptr, textWidth);
      if (current && motion && !line.text.empty()) {
        // LRCLIB gives line timestamps, so the within-line sweep is interpolated, not word timing.
        const double end = i + 1 < (int)lyrics.lines.size() ? lyrics.lines[i + 1].time
            : std::max(line.time + 1.0, std::min(g.player.Duration(), line.time + 8.0));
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

void LyricsDrawer(const Fonts& f, ImVec2 min, ImVec2 max) {
  if (!g.lyricsOpen) return;
  min += ImVec2(S(14), S(14));
  max -= ImVec2(S(14), S(14));
  const float w = std::min(S(420), max.x - min.x);
  const ImVec2 a{max.x - w, min.y};
  ImGui::SetCursorScreenPos(a);
  ImGui::BeginChild("##lyrics", {w, max.y - min.y}, ImGuiChildFlags_None,
                    ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoScrollbar);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const Song* song = g.player.Current();
  const float radius = S(18);
  dl->AddRectFilled(a, max, IM_COL32(12, 14, 18, 246), radius);
  if (song) {
    float fade = 0;
    if (const ImTextureID art = artwork::Get(song->artwork, S(64), &fade)) {
      // Magnify a small patch into a diffused album-colour wash beneath the glass.
      dl->AddImageRounded(art, a, max, {0.46f, 0.46f}, {0.54f, 0.54f}, Ink(0.22f * fade), radius);
    }
  }
  dl->AddRectFilled(a, max, IM_COL32(8, 10, 14, 120), radius);
  dl->AddRectFilled(a + ImVec2(S(1), S(1)), {max.x - S(1), a.y + S(101)}, Ink(0.025f), radius);
  dl->AddRect(a, max, Ink(0.14f), radius);
  dl->AddLine({a.x + radius, a.y + S(1)}, {max.x - radius, a.y + S(1)}, Ink(0.18f));
  const float x = a.x + S(24), width = w - S(48);
  dl->AddText(f.heading, Fs(f.heading), {x, a.y + S(24)}, Ink(1), "Lyrics");
  if (IconButton(dl, "##lyricsclose", Icon::WinClose, {max.x - S(28), a.y + S(34)}, S(28), S(10), 0.6f))
    g.lyricsOpen = false;
  if (song) {
    draw::TextEllipsis(dl, f.medium, Fs(f.medium), {x, a.y + S(58)}, Ink(0.93f), song->title.c_str(), width);
    draw::TextEllipsis(dl, f.detail, Fs(f.detail), {x, a.y + S(80)}, Ink(ink::kSecondary), song->artist.c_str(), width);
  }
  ImGui::SetCursorScreenPos({x, a.y + S(112)});
  ImGui::BeginChild("##lyricstext", {width, std::max(S(1), max.y - a.y - S(162))});
  const int64_t id = song ? song->id : 0;
  if (g.lyricsSongId != id) {
    ImGui::SetScrollY(0);
    g.lyricsSongId = id;
    g.lyricsFollow = true;
    g.lyricsLastTime = -100;
  }
  BOOL motion = TRUE;
  SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &motion, 0);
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
      if (ImGui::Button("Retry", {S(80), S(32)})) catalog::RetryLyrics(id);
    } else if (lyrics.instrumental) ImGui::TextUnformatted("Instrumental — no lyrics.");
    else if (!lyrics.lines.empty()) {
      synced = true;
      KaraokeLyrics(f, lyrics, std::max(S(1), ImGui::GetContentRegionAvail().x), motion != FALSE);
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
  if (LinkText(dl, "##lyricssource", f.detail, Fs(f.detail), {x, max.y - S(27)}, "Lyrics by LRCLIB", S(120), ink::kSecondary))
    OpenUrl("https://lrclib.net");
  if (synced && LinkText(dl, "##lyricsfollow", f.detail, Fs(f.detail), {max.x - S(143), max.y - S(27)},
                        g.lyricsFollow ? "Following lyrics" : "Resume live lyrics", S(120), g.lyricsFollow ? 0.7f : 1.0f))
    g.lyricsFollow = !g.lyricsFollow;
  ImGui::EndChild();
}

void QueueDrawer(const Fonts& f, ImVec2 min, ImVec2 max) {
  const float open = Anim(ImGui::GetID("##queueopen"), g.queueOpen ? 1.0f : 0.0f, 16.0f);
  if (open < 0.01f) return;
  const float w = S(360);
  const ImVec2 a{max.x - w * open, min.y};
  ImGui::SetCursorScreenPos(a);
  ImGui::BeginChild("##queue", {w, max.y - min.y}, ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(a, {a.x + w, max.y}, theme::kSurface);
  dl->AddLine({a.x + 0.5f, a.y}, {a.x + 0.5f, max.y}, Ink(ink::kBorder));
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float x = origin.x + S(22), cw = w - S(44);
  float y = origin.y + S(22);

  dl->AddText(f.heading, Fs(f.heading), {x, y}, Ink(1), "Up next");
  if (IconButton(dl, "##queueclose", Icon::WinClose, {x + cw - S(8), y + Fs(f.heading) / 2}, S(28), S(10), 0.6f)) g.queueOpen = false;
  y += Fs(f.heading) + S(6);
  const char* mode = g.player.Repeat() == "one" ? "Repeating this song" : g.player.Shuffle() ? "Shuffled" : g.player.Repeat() == "all" ? "Repeating the queue" : "Playing in order";
  dl->AddText(f.detail, Fs(f.detail), {x, y}, Ink(ink::kFaint), mode);
  y += Fs(f.detail) + S(8);
  dl->AddText(f.detail, Fs(f.detail), {x, y}, Ink(ink::kSecondary), "Drag to reorder. Click \xC3\x97 to remove.");
  y += Fs(f.detail) + S(22);

  const auto upcoming = g.player.Queue();
  uint64_t removeId = 0, moveId = 0, beforeId = 0, playId = 0;
  auto row = [&](const Song& s, const char* id, bool current, int index = -1) {
    const uint64_t entryId = current ? 0 : upcoming[index].id;
    const ImVec2 ra{x - S(8), y}, rb{x + cw + S(8), y + S(54)};
    const Hit hit = HitArea(id, ra, {rb.x - ra.x - (current ? 0 : S(30)), rb.y - ra.y});
    if (!current && ImGui::BeginDragDropSource()) {
      ImGui::SetDragDropPayload("SOM_QUEUE", &entryId, sizeof entryId);
      ImGui::TextUnformatted(s.title.c_str());
      ImGui::TextUnformatted(s.artist.c_str());
      ImGui::EndDragDropSource();
    }
    if (!current && ImGui::BeginDragDropTarget()) {
      if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("SOM_QUEUE", ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
        const bool after = ImGui::GetIO().MousePos.y >= y + S(27);
        const float lineY = after ? rb.y : ra.y;
        dl->AddLine({ra.x, lineY}, {rb.x, lineY}, Ink(0.9f), S(2));
        if (payload->IsDelivery() && payload->DataSize == sizeof(uint64_t)) {
          moveId = *static_cast<const uint64_t*>(payload->Data);
          beforeId = after ? (index + 1 < (int)upcoming.size() ? upcoming[index + 1].id : 0) : entryId;
        }
      }
      ImGui::EndDragDropTarget();
    }
    if (current || hit.hover > 0.001f) dl->AddRectFilled(ra, rb, Ink(current ? ink::kActive : ink::kHover * hit.hover), S(8));
    const float artX = x + (current ? 0 : S(14));
    if (!current) {
      for (int dot = 0; dot < 3; ++dot) {
        dl->AddCircleFilled({x - S(2), y + S(21.0f + dot * 6.0f)}, S(1), Ink(ink::kSecondary));
        dl->AddCircleFilled({x + S(3), y + S(21.0f + dot * 6.0f)}, S(1), Ink(ink::kSecondary));
      }
    }
    Art(dl, s.artwork, s.albumId, {artX, y + S(8)}, S(38), S(4));
    const float tw = x + cw - S(38) - (artX + S(50));
    draw::TextEllipsis(dl, current ? f.medium : f.body, Fs(f.body), {artX + S(50), y + S(9)}, Ink(current ? 1.0f : 0.93f), s.title.c_str(), tw);
    draw::TextEllipsis(dl, f.detail, Fs(f.detail), {artX + S(50), y + S(29)}, Ink(ink::kSecondary), s.artist.c_str(), tw);
    if (current && Playing()) draw::Waveform(dl, {x + cw - S(20), y + S(27)}, S(12), S(1.5f), S(1.5f), 4, Time(), true, Ink(0.85f));
    else if (current) {
      const std::string time = Clock(s.durationMs / 1000.0);
      const float tww = draw::TextWidth(f.detail, Fs(f.detail), time.c_str());
      dl->AddText(f.detail, Fs(f.detail), {x + cw - tww, y + (S(54) - Fs(f.detail)) / 2}, Ink(ink::kMuted), time.c_str());
    }
    if (!current) {
      if (IconButton(dl, "##remove", Icon::WinClose, {x + cw - S(7), y + S(27)}, S(28), S(10), ink::kSecondary)) removeId = entryId;
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("Remove from queue");
      if (hit.rightClicked) ImGui::OpenPopup("##queueactions");
      if (ImGui::BeginPopup("##queueactions")) {
        if (ImGui::MenuItem("Play now")) playId = entryId;
        if (ImGui::MenuItem("Move up", nullptr, false, index > 0)) {
          moveId = entryId; beforeId = upcoming[index - 1].id;
        }
        if (ImGui::MenuItem("Move down", nullptr, false, index + 1 < (int)upcoming.size())) {
          moveId = entryId; beforeId = index + 2 < (int)upcoming.size() ? upcoming[index + 2].id : 0;
        }
        if (ImGui::MenuItem("Remove from queue")) removeId = entryId;
        ImGui::Separator();
        if (ImGui::MenuItem("Song options...")) OpenSongMenu(s);
        ImGui::EndPopup();
      }
    } else if (hit.rightClicked) OpenSongMenu(s);
    y += S(56);
    return hit.pressed;
  };

  const float cap = Fs(f.caption);
  if (const Song* current = g.player.Current()) {
    draw::TextTracked(dl, f.caption, cap, {x, y}, Ink(ink::kGhost), "NOW PLAYING", cap * 0.11f);
    y += cap + S(10);
    const Song copy = *current;
    row(copy, "##queuecurrent", true);
    y += S(14);
  }
  draw::TextTracked(dl, f.caption, cap, {x, y}, Ink(ink::kGhost), "NEXT", cap * 0.11f);
  y += cap + S(10);
  if (upcoming.empty()) {
    dl->AddText(f.detail, Fs(f.detail), {x, y}, Ink(ink::kSecondary), "Nothing queued. Right-click a song to add it.");
    y += S(30);
  }
  for (size_t i = 0; i < upcoming.size(); ++i) {
    ImGui::PushID(std::to_string(upcoming[i].id).c_str());
    if (row(upcoming[i].song, "##queuerow", false, (int)i)) playId = upcoming[i].id;
    ImGui::PopID();
  }
  // Apply edits after drawing the snapshot, so a click never invalidates another row.
  if (removeId) g.player.RemoveQueued(removeId);
  if (moveId) g.player.MoveQueued(moveId, beforeId);
  if (playId) g.player.PlayQueued(playId);
  ImGui::SetCursorScreenPos({origin.x, y});
  ImGui::Dummy({1, S(20)});
  ImGui::EndChild();
}

// --- Song menu (right-click) -------------------------------------------------------------------

void SongMenu(const Fonts& f) {
  if (g.openMenu) { ImGui::OpenPopup("##songmenu"); g.openMenu = false; }
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {S(6), S(6)});
  ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, S(10));
  ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, S(1));
  if (ImGui::BeginPopup("##songmenu")) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const Song s = g.menuSong;
    const bool liked = library::IsLiked(s.id);
    struct Item { const char* label; int action; bool enabled; };
    const Item items[] = {
      {"Play next", 0, true}, {"Add to queue", 1, true},
      {"Go to album", 2, s.albumId != 0}, {"Go to artist", 3, s.artistId != 0},
      {liked ? "Remove from Liked songs" : "Add to Liked songs", 4, true},
      {"Open in Apple Music", 5, !s.viewUrl.empty()},
    };
    const float w = S(230), h = S(32);
    for (const Item& item : items) {
      if (item.action == 2 || item.action == 4) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        dl->AddLine({p.x + S(8), p.y + S(4)}, {p.x + w - S(8), p.y + S(4)}, Ink(ink::kHairline));
        ImGui::Dummy({w, S(9)});
      }
      ImGui::PushID(item.action);
      const ImVec2 p = ImGui::GetCursorScreenPos();
      const Hit hit = HitArea("##menuitem", p, {w, h});
      if (item.enabled && hit.hover > 0.001f) dl->AddRectFilled(p, p + ImVec2(w, h), Ink(0.08f * hit.hover), S(6));
      dl->AddText(f.body, Fs(f.body), {p.x + S(12), p.y + (h - Fs(f.body)) / 2}, Ink(item.enabled ? 0.92f : 0.3f), item.label);
      if (hit.pressed && item.enabled) {
        switch (item.action) {
          case 0: g.player.PlayNext(s); break;
          case 1: g.player.AddToQueue(s); break;
          case 2: Go({View::Album, s.albumId}); break;
          case 3: Go({View::Artist, s.artistId}); break;
          case 4: library::ToggleLike(s); break;
          case 5: OpenUrl(s.viewUrl); break;
        }
        ImGui::CloseCurrentPopup();
      }
      ImGui::PopID();
    }
    ImGui::EndPopup();
  }
  ImGui::PopStyleVar(3);
}

// --- Transport bar -----------------------------------------------------------------------------

void Transport(ImDrawList* dl, const Fonts& f, ImVec2 min, ImVec2 max) {
  const float W = max.x;
  dl->AddRectFilled(min, max, theme::kSurface);
  dl->AddLine({min.x, min.y + 0.5f}, {max.x, min.y + 0.5f}, Ink(ink::kHairline));

  const Song* current = g.player.Current();
  const Song s = current ? *current : Song{};
  const float cw = std::min(S(620), W - S(2 * 330));
  const float cx = W / 2;
  const bool playing = Playing();

  // Left: what's playing.
  const float coverS = S(56);
  const ImVec2 coverP{min.x + S(18), min.y + (max.y - min.y - coverS) / 2};
  if (current) Art(dl, s.artwork, s.albumId, coverP, coverS, S(6));
  else draw::Cover(dl, coverP, coverS, 0, S(6), -1);
  const float tx = coverP.x + coverS + S(14);
  const float textRoom = cx - cw / 2 - tx - S(56);
  if (current) {
    const float titleW = std::min(draw::TextWidth(f.medium, Fs(f.medium), s.title.c_str()), textRoom);
    if (LinkText(dl, "##bartitle", f.medium, Fs(f.medium), {tx, coverP.y + S(9)}, s.title, textRoom, 1.0f) && s.albumId) Go({View::Album, s.albumId});
    if (LinkText(dl, "##barartist", f.detail, Fs(f.detail), {tx, coverP.y + S(31)}, s.artist, textRoom, ink::kSecondary) && s.artistId) Go({View::Artist, s.artistId});
    const bool liked = library::IsLiked(s.id);
    if (IconButton(dl, "##barlike", liked ? Icon::HeartFilled : Icon::Heart, {tx + titleW + S(22), coverP.y + S(9) + Fs(f.medium) / 2}, S(30), S(16), liked ? 1.0f : 0.5f))
      library::ToggleLike(s);
  } else {
    dl->AddText(f.medium, Fs(f.medium), {tx, coverP.y + S(9)}, Ink(0.6f), "Not playing");
    dl->AddText(f.detail, Fs(f.detail), {tx, coverP.y + S(31)}, Ink(ink::kFaint), "Pick a song to start.");
  }

  // The demo places the hairline progress bar and time labels above its transport controls.
  const float cy = min.y + S(65);
  const bool has = current != nullptr;
  if (IconButton(dl, "##shuffle", Icon::Shuffle, {cx - S(104), cy}, S(34), S(17), ink::kSecondary, g.player.Shuffle(), has)) g.player.ToggleShuffle();
  if (IconButton(dl, "##prev", Icon::Previous, {cx - S(54), cy}, S(36), S(19), ink::kBody, false, has)) g.player.Previous();
  {
    const Hit h = HitArea("##play", {cx - S(21), cy - S(21)}, {S(42), S(42)});
    const float r = S(19) * (h.held ? 0.93f : 1.0f + 0.05f * h.hover);
    dl->AddCircleFilled({cx, cy}, r, Ink(has ? 1.0f : 0.25f), 40);
    draw::DrawIcon(dl, playing ? Icon::Pause : Icon::Play, {cx + (playing ? 0 : S(1)), cy}, S(17) * r / S(19), theme::kOnInk);
    if (g.player.Matching()) {
      // Looking up the song's YouTube upload.
      const float t = Time() * 5.0f;
      dl->PathArcTo({cx, cy}, S(25), t, t + 1.9f, 32);
      dl->PathStroke(Ink(0.7f), 0, S(2));
      g.animating = true;
    }
    if (h.pressed && has) g.player.Toggle();
  }
  if (IconButton(dl, "##next", Icon::Next, {cx + S(54), cy}, S(36), S(19), ink::kBody, false, has)) g.player.Next();
  if (IconButton(dl, "##repeat", g.player.Repeat() == "one" ? Icon::RepeatOne : Icon::Repeat, {cx + S(104), cy}, S(34), S(17), ink::kSecondary, g.player.Repeat() != "off", has))
    g.player.CycleRepeat();

  const float py = min.y + S(17);
  const float barX = cx - cw / 2, barW = cw;
  const double duration = std::max(1.0, g.player.Duration());
  float fraction = g.seeking ? g.seekFraction : (float)(g.player.DisplayTime() / duration);
  bool released = false;
  g.seeking = Slider(dl, "##progress", {barX, py}, barW, fraction, released) && g.player.Loaded();
  if (g.seeking) g.seekFraction = fraction;
  if (released && g.player.Loaded()) g.player.Seek(fraction * duration);
  const std::string elapsed = Clock(fraction * duration), total = has ? Clock(duration) : "0:00";
  const float tw = draw::TextWidth(f.caption, Fs(f.caption), total.c_str());
  dl->AddText(f.caption, Fs(f.caption), {barX, py + S(9)}, Ink(0.396f), elapsed.c_str());
  dl->AddText(f.caption, Fs(f.caption), {barX + barW - tw, py + S(9)}, Ink(0.396f), total.c_str());

  // Right: queue and volume.
  const float vw = S(104);
  const float vx = W - S(30) - vw, vy = (min.y + max.y) / 2;
  if (LinkText(dl, "##lyricsbutton", f.detail, Fs(f.detail), {vx - S(132), vy - Fs(f.detail) / 2},
               "Lyrics", S(48), g.lyricsOpen ? 1.0f : ink::kSecondary)) {
    g.lyricsOpen = !g.lyricsOpen;
    if (g.lyricsOpen) {
      g.queueOpen = false;
      g.lyricsFollow = true;
      g.lyricsLastTime = -100;
    }
  }
  if (IconButton(dl, "##queue", Icon::Queue, {vx - S(66), vy}, S(34), S(18), ink::kBody, g.queueOpen)) {
    g.queueOpen = !g.queueOpen;
    if (g.queueOpen) g.lyricsOpen = false;
  }
  const bool muted = g.player.Muted() || g.player.Volume() <= 0.001f;
  if (IconButton(dl, "##mute", muted ? Icon::VolumeMuted : Icon::Volume, {vx - S(22), vy}, S(32), S(18), ink::kBody)) g.player.ToggleMute();
  float volume = muted ? 0.0f : g.player.Volume();
  bool volumeReleased = false;
  const bool dragging = Slider(dl, "##volume", {vx, vy}, vw, volume, volumeReleased);
  if (dragging && std::fabs(volume - g.player.Volume()) > 0.004f) g.player.SetVolume(volume);
  if (volumeReleased) { g.settings.volume = g.player.Volume(); SaveSettings(g.settings); }
}

void ErrorToast(const Fonts& f, float left, float right, float bottom) {
  if (g.player.ErrorSerial() != g.errorSeen) { g.errorSeen = g.player.ErrorSerial(); g.errorShownAt = ImGui::GetTime(); }
  const double age = ImGui::GetTime() - g.errorShownAt;
  const std::string& message = g.player.Error();
  if (age > 6.0 || message.empty()) return;
  const float alpha = (float)std::clamp(std::min(age / 0.2, (6.0 - age) / 0.4), 0.0, 1.0);
  g.animating = true;
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  const float tw = draw::TextWidth(f.body, Fs(f.body), message.c_str());
  const ImVec2 size{tw + S(40), S(42)};
  const ImVec2 a{(left + right - size.x) / 2, bottom - size.y - S(18) + S(6) * (1 - alpha)};
  dl->AddRectFilled(a, a + size, draw::WithAlpha(theme::kSurface2, alpha), size.y / 2);
  dl->AddRect(a, a + size, Ink(0.12f * alpha), size.y / 2, 0, S(1));
  dl->AddText(f.body, Fs(f.body), a + ImVec2(S(20), (size.y - Fs(f.body)) / 2), Ink(0.9f * alpha), message.c_str());
}

void Shortcuts() {
  const ImGuiIO& io = ImGui::GetIO();
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false)) { g.focusSearch = true; Go({View::Search}); return; }
  if (ImGui::IsMouseClicked(3)) Back();
  if (ImGui::IsMouseClicked(4)) Forward();
  if (io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false)) { Back(); return; }
  if (io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_RightArrow, false)) { Forward(); return; }
  if (io.WantTextInput) return;
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) { g.queueOpen = false; g.lyricsOpen = false; }
  if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) g.player.Toggle();
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_RightArrow, false)) g.player.Next();
  else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow) && g.player.Loaded()) g.player.Seek(std::min(g.player.DisplayTime() + 5, g.player.Duration()));
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false)) g.player.Previous();
  else if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) && g.player.Loaded()) g.player.Seek(std::max(g.player.DisplayTime() - 5, 0.0));
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_UpArrow)) g.player.SetVolume(g.player.Volume() + 0.05f);
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_DownArrow)) g.player.SetVolume(g.player.Volume() - 0.05f);
  if (ImGui::IsKeyPressed(ImGuiKey_L, false))
    if (const Song* s = g.player.Current()) library::ToggleLike(*s);
}

} // namespace

void AppInit(HWND hwnd, PlayerHost* host, ID3D11Device* device) {
  g.hwnd = hwnd;
  g.settings = LoadSettings();
  artwork::Init(device);
  catalog::Init();
  library::Load();
  g.player.Attach(host, g.settings.volume);
  g.player.onSongStarted = [](const Song& s) { library::AddRecent(s); };
  if (!library::Recent().empty()) g.player.Restore(library::Recent().front());
}

void AppApplyStyle(float dpi) {
  g.dpi = dpi;
  ImGuiStyle& st = ImGui::GetStyle();
  st = ImGuiStyle();
  st.WindowPadding = {0, 0};
  st.WindowBorderSize = 0;
  st.ChildBorderSize = 0;
  st.FramePadding = {S(2), S(6)};
  st.ItemSpacing = {0, 0};
  st.ScrollbarSize = S(9);
  st.ScrollbarRounding = S(8);
  const auto c = [](ImU32 col) { return ImGui::ColorConvertU32ToFloat4(col); };
  ImVec4* colors = st.Colors;
  colors[ImGuiCol_WindowBg] = c(theme::kBg);
  colors[ImGuiCol_ChildBg] = {0, 0, 0, 0};
  colors[ImGuiCol_PopupBg] = c(theme::kSurface2);
  colors[ImGuiCol_Border] = c(Ink(0.1f));
  colors[ImGuiCol_Text] = {1, 1, 1, 1};
  colors[ImGuiCol_TextDisabled] = c(Ink(ink::kMuted));
  colors[ImGuiCol_FrameBg] = {0, 0, 0, 0};
  colors[ImGuiCol_FrameBgHovered] = {0, 0, 0, 0};
  colors[ImGuiCol_FrameBgActive] = {0, 0, 0, 0};
  colors[ImGuiCol_TextSelectedBg] = c(Ink(0.25f));
  colors[ImGuiCol_ScrollbarBg] = {0, 0, 0, 0};
  colors[ImGuiCol_ScrollbarGrab] = c(Ink(0.16f));
  colors[ImGuiCol_ScrollbarGrabHovered] = c(Ink(0.3f));
  colors[ImGuiCol_ScrollbarGrabActive] = c(Ink(0.45f));
}

void AppFrame(const Fonts& f, float dpi) {
  g.dpi = dpi;
  g.animating = false;
  net::Pump();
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
  if (g.playAlbumWhenLoaded) {
    const AlbumPage& page = catalog::GetAlbum(g.playAlbumWhenLoaded);
    if (page.state == Load::Ready) {
      if (!page.songs.empty()) g.player.PlayList(page.songs, 0);
      g.playAlbumWhenLoaded = 0;
    } else if (page.state == Load::Failed) {
      g.playAlbumWhenLoaded = 0;
    }
  }

  const ImGuiIO& io = ImGui::GetIO();
  const float W = io.DisplaySize.x, H = io.DisplaySize.y;
  ImGui::SetNextWindowPos({0, 0});
  ImGui::SetNextWindowSize({W, H});
  ImGui::Begin("##som", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
               ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav);
  ImDrawList* dl = ImGui::GetWindowDrawList();

  const float titleH = S(44), barH = S(92), sideW = S(232);
  Shortcuts();
  TitleBar(dl, f, W, titleH);
  Sidebar(dl, f, {0, titleH}, {sideW, H - barH});
  Transport(dl, f, {0, H - barH}, {W, H});
  MainContent(f, {sideW, titleH}, {W, H - barH});
  QueueDrawer(f, {sideW, titleH}, {W, H - barH});
  LyricsDrawer(f, {sideW, titleH}, {W, H - barH});
  SongMenu(f);
  ErrorToast(f, sideW, W, H - barH);

  ImGui::End();
  if (artwork::Animating() || ImGui::IsMouseDragging(ImGuiMouseButton_Left)) g.animating = true;
}

void AppOnPlayerMessage(const std::string& json) { g.player.OnMessage(json); }

void AppOnMediaKey(int cmd) {
  switch (cmd) {
    case APPCOMMAND_MEDIA_PLAY_PAUSE: g.player.Toggle(); break;
    case APPCOMMAND_MEDIA_PLAY: if (!g.player.ShowPlaying()) g.player.Toggle(); break;
    case APPCOMMAND_MEDIA_PAUSE: case APPCOMMAND_MEDIA_STOP: g.player.Pause(); break;
    case APPCOMMAND_MEDIA_NEXTTRACK: g.player.Next(); break;
    case APPCOMMAND_MEDIA_PREVIOUSTRACK: g.player.Previous(); break;
  }
}

void AppShutdown() {
  g.settings.volume = g.player.Volume();
  SaveSettings(g.settings);
}

const Chrome& AppChrome() { return g.chrome; }

int AppIdleWaitMs() {
  if (g.animating || g.seeking) return 0;
  if (g.player.ShowPlaying()) return 33; // waveforms and progress at ~30 fps
  return 250;
}

} // namespace som
