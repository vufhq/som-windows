#define IMGUI_DEFINE_MATH_OPERATORS
#include "window.h"
#include <algorithm>
#include "../artwork.h"
#include "../gpu.h"
#include "../update.h"
#include "commands.h"
#include "imgui_internal.h"

namespace som::ui {

using namespace look;

namespace {

constexpr float kBar = 52;          // the Mac's toolbar
constexpr float kButton = 46;       // one of the window's own three
constexpr float kBottom = 60 + 14;  // the player bar and what is under it
constexpr ImGuiWindowFlags kPlain = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
                                    ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse;

// A layer of the window: what is made later lies over what was made before, and keeps the pointer from it.
class Layer {
public:
  Layer(const char* name, const Box& box) {
    ImGui::SetNextWindowPos(box.Min());
    ImGui::BeginChild(name, {std::max(1.0f, box.w), std::max(1.0f, box.h)}, ImGuiChildFlags_None, kPlain);
    Dl()->PushClipRectFullScreen(); // shadows go past the edges
  }
  ~Layer() {
    Dl()->PopClipRect();
    ImGui::EndChild();
  }
  Layer(const Layer&) = delete;
};

// One over the whole window and all its layers.
class Sheet {
public:
  Sheet(const char* name, const Box& window, ImGuiWindowFlags more = 0) {
    ImGui::SetNextWindowPos(window.Min());
    ImGui::SetNextWindowSize({window.w, window.h});
    ImGui::Begin(name, nullptr, kPlain | more);
    if (!(more & ImGuiWindowFlags_NoBringToFrontOnFocus)) ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
  }
  ~Sheet() { ImGui::End(); }
  Sheet(const Sheet&) = delete;
};

} // namespace

Window::Window(AppModel& app, Host host) : ui(app, std::move(host)), app_(app), notices_(app), account_(app.account.GetState()) {}
Window::~Window() = default;

void Window::Frame() {
  ForgetWakes();
  grip_ = {};
  ui.glass = 0;
  const ImVec2 size = ImGui::GetIO().DisplaySize;
  const Box window{0, 0, size.x, size.y};
  const std::pair<ImGuiStyleVar, float> flat[] = {{ImGuiStyleVar_WindowBorderSize, 0.0f}, {ImGuiStyleVar_ChildBorderSize, 0.0f}, {ImGuiStyleVar_WindowRounding, 0.0f}, {ImGuiStyleVar_DisabledAlpha, 1.0f}};
  for (const auto& [name, value] : flat) ImGui::PushStyleVar(name, value);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
  {
    const Sheet sheet("##som", window, ImGuiWindowFlags_NoBringToFrontOnFocus);
    Fill(window, kBg);
    if (app_.account.GetState() != account_) {
      account_ = app_.account.GetState();
      veil_.Jump(1);
      if (account_ != Account::State::SignedIn) ui.settingsOpen = ui.shell.fullPlayerOpen = ui.shell.panelOpen = false;
    }
    if (account_ == Account::State::SignedIn) Main(window);
    else Gate(window);
    WindowButtons(window);
    if (const float veil = veil_.To(0, Curve::EaseInOut, 0.3f); veil > 0) {
      const Layer layer("##veil", {0, 0, 1, 1});
      Fill(window, Faded(kBg, veil));
    }
  }
  if (account_ == Account::State::SignedIn) {
    const Sheet sheet("##notices", window, ImGuiWindowFlags_NoInputs);
    notices_.Draw(app_, window);
  }
  Sheets(window);
  ImGui::PopStyleVar((int)std::size(flat) + 1);
  DrawHint();
  if (artwork::Animating()) Animate();
}

void Window::Gate(const Box& window) {
  const Layer layer("##gate", window);
  std::vector<Box> presses;
  CollectPresses(&presses);
  if (account_ == Account::State::SignedOut) signIn_.Draw(ui, window);
  else AccountUnavailable(ui, window);
  CollectPresses(nullptr);
  grip_ = {{0, 0, window.w, S(kBar)}, std::move(presses)};
  pages_.clear();
}

void Window::Main(const Box& window) {
  Commands(ui).Keys();
  ui.shell.PlaylistsChanged(app_.playlists);
  SyncPages();
  grip_.band = {0, 0, window.w, S(kBar)};

  Shell& shell = ui.shell;
  if (!shell.fullPlayerOpen && std::exchange(ui.filledByPlayer, false) && ui.host.fullScreen && ui.host.toggleFullScreen) ui.host.toggleFullScreen();
  const float full = fullShown_.To(shell.fullPlayerOpen ? 1.0f : 0.0f, Curve::Smooth, 0.3f);
  if (full < 1) {
    // Under the full player nothing hears of the pointer.
    ImGui::BeginDisabled(shell.fullPlayerOpen);
    if (!shell.fullPlayerOpen) CollectPresses(&grip_.holes);
    const float shown = sidebarShown_.To(sidebarOpen_ ? 1.0f : 0.0f, Curve::Smooth, 0.25f), side = Snap(S(sidebar_) * shown);
    const Box detail{side, 0, window.w - side, window.h};
    CollectPresses(nullptr);
    ShowPage(detail);
    if (!shell.fullPlayerOpen) CollectPresses(&grip_.holes);
    Toolbar(detail);
    CollectPresses(nullptr);
    if (shown > 0) Sidebar({side - Snap(S(sidebar_)), 0, Snap(S(sidebar_)), window.h});

    const float width = std::min(detail.w - S(48), S(PlayerBar::kMaxWidth));
    const Box bar{Snap(detail.Center().x - width / 2), window.h - S(14 + PlayerBar::kHeight), width, S(PlayerBar::kHeight)};
    {
      const Layer layer("##bar", bar);
      bar_.Draw(ui, bar);
    }
    if (const float open = panelShown_.To(shell.panelOpen ? 1.0f : 0.0f, Curve::Smooth, 0.3f); open > 0.001f) {
      const float across = S(SidePanel::kWidth);
      const Box box{Snap(window.w - S(12) - across * open), S(kBar + 8), across, window.h - S(kBar + 8 + 88)};
      const Layer layer("##panel", box);
      const Group group;
      ImGui::BeginDisabled(!shell.panelOpen);
      panel_.Draw(ui, box);
      ImGui::EndDisabled();
      group.Fade(open);
    } else if (!shell.panelOpen) panel_.Closed();
    ImGui::EndDisabled();
  }
  if (full > 0.001f) {
    const Layer layer("##full", window);
    const Group group;
    if (shell.fullPlayerOpen) CollectPresses(&grip_.holes);
    ImGui::BeginDisabled(!shell.fullPlayerOpen);
    full_.Draw(ui, window);
    ImGui::EndDisabled();
    CollectPresses(nullptr);
    group.Fade(full);
  } else if (!shell.fullPlayerOpen) {
    full_.Closed();
    shell.fullPlayerQueue = false;
  }
}

// --- Pages ------------------------------------------------------------------------------------------

void Window::SyncPages() {
  const std::vector<Route>& path = ui.shell.Path();
  const bool fresh = pages_.empty() || visit_ != ui.shell.Visit();
  if (fresh) {
    visit_ = ui.shell.Visit();
    pages_.clear();
    routes_.clear();
    pages_.push_back(MakePage(ui.shell.Current()));
  }
  size_t same = 0;
  while (same < routes_.size() && same < path.size() && routes_[same] == path[same]) ++same;
  if (!fresh && same == routes_.size() && same == path.size()) return;
  pages_.resize(same + 1);
  routes_.resize(same);
  for (; same < path.size(); ++same) {
    routes_.push_back(path[same]);
    pages_.push_back(MakePage(path[same]));
  }
  pages_.back()->Appear(ui);
}

void Window::ShowPage(const Box& detail) {
  Page& page = *pages_.back();
  const Layer layer("##page", detail);
  const Clip clip(detail);
  const Id scope((int64_t)&page);
  const float top = S(kBar);
  page.view = {detail.x, top, detail.w, detail.h - top - S(kBottom)};
  page.Behind(ui, detail);
  Flow flow{detail.x + S(layout::kPagePadding), top - ScrollDown(page.scroll, detail, page.content), detail.w - S(layout::kPagePadding * 2)};
  const float from = flow.y;
  page.Draw(ui, flow);
  page.content = top + flow.y - from + S(24 + kBottom);
  const Box lane{detail.x, S(kBar + page.BarHeight(ui)), detail.w, detail.h - S(kBar + page.BarHeight(ui))};
  ScrollBar(page.scroll, "bar", lane, page.content - (detail.h - lane.h));
}

void Window::Toolbar(const Box& detail) {
  Page& page = *pages_.back();
  const float under = S(page.BarHeight(ui));
  const Box box{detail.x, 0, detail.w, S(kBar) + under};
  const Layer layer("##toolbar", box);
  const Id scope((int64_t)&page);
  if (page.scroll.at > 0) {
    const Group group;
    gpu::Glass(Dl(), 2, box.Min(), box.Max(), 0, S(24), 1.5f, Hex(0x0C0C10, 0.62f));
    Hairline(box.x, box.Bottom() - 1, box.w);
    group.Fade(page.scroll.at / S(14));
  }
  const float middle = S(kBar) / 2;
  float left = box.x + S(10);
  const auto round = [&](const char* id, float x, Icon icon, float size, bool enabled) {
    const Box place{x, Snap(middle - S(15)), S(30), S(30)};
    const Touch t = Press(id, place, enabled);
    if (t.hovered) Fill(place, Ink(0.08f), S(7));
    Symbol(icon, place.Center(), size, Ink((enabled ? ink::kBody : ink::kGhost) * Dim(t)), Weight::Medium);
    return t.clicked;
  };
  if (!sidebarOpen_) {
    MenuButton(left);
    left += S(30 + 6);
    if (round("sidebar", left, Icon::Sidebar, 16, true)) sidebarOpen_ = true;
    Hint("Show Sidebar");
    left += S(30 + 6);
  } else left += S(4);
  if (ui.shell.CanGoBack() && round("back", left, Icon::ChevronLeft, 15, true)) ui.shell.Back();

  float right = box.Right() - S(kButton * 3 + 10);
  if (const char* hint = page.SearchHint()) {
    const float width = std::min(S(220), right - left - S(110));
    const Box field{right - width, Snap(middle - S(14)), width, S(28)};
    Fill(field, Ink(0.08f), S(7));
    Symbol(Icon::Magnifier, {field.x + S(15), middle}, 13, Ink(ink::kSecondary));
    const bool clear = !page.search.empty();
    if (clear) {
      const Box place{field.Right() - S(24), field.y + S(4), S(20), S(20)};
      const Touch t = Press("clear search", place);
      Symbol(Icon::Xmark, place.Center(), 10, Ink(ink::kSecondary * Dim(t)), Weight::Bold);
      if (t) {
        page.search.clear();
        ImGui::ClearActiveID();
      }
    }
    const FieldTouch t = Field("search", {field.x + S(28), field.y, field.w - S(clear ? 56.0f : 36.0f), field.h}, page.search, {.hint = hint, .focus = std::exchange(ui.focusSearch, false), .size = 13});
    Border(field, Ink(t.active ? 0.3f : 0.06f), S(7));
    if (t.escaped) page.search.clear();
    if (t.submitted) page.Submitted(ui);
    right = field.x - S(8);
  } else ui.focusSearch = false;
  if (round("forward", right - S(30), Icon::ChevronRight, 15, ui.shell.CanGoForward())) ui.shell.Forward();
  right -= S(30 + 6);
  if (page.HasButton(ui)) page.Button(ui, {right - S(30), Snap(middle - S(15)), S(30), S(30)});
  if (under > 0.5f) {
    const Box bar{box.x, S(kBar), box.w, under};
    const Clip clip({bar.x, bar.y - S(4), bar.w, bar.h + S(4)});
    const Group group;
    page.Bar(ui, bar);
    group.Fade(under / S(32));
  }
}

// --- Sidebar ----------------------------------------------------------------------------------------

bool Window::SidebarRow(const char* id, const Box& box, const std::string& title, bool chosen, const std::function<void(const Box&)>& icon) {
  const Touch t = Press(id, box);
  if (chosen) Fill(box, kSurface2, S(radius::kArt));
  else if (t.hovered) Fill(box, Ink(ink::kHover), S(radius::kArt));
  const Group group;
  const Box picture{box.x + S(10), Snap(box.Center().y - S(9)), S(18), S(18)};
  icon(picture);
  const float x = picture.Right() + S(8);
  TextIn({x, box.y, box.Right() - S(10) - x, box.h}, Ink(chosen ? 1 : 0.85f), title, Sys(13, Weight::Medium));
  group.Fade(Dim(t));
  return t.clicked;
}

// Every command and its shortcut, as in the Mac's menu bar.
void Window::MenuButton(float x) {
  const Box place{x, Snap(S(kBar) / 2 - S(15)), S(30), S(30)};
  const Touch t = Press("menu", place);
  Hint("Menu");
  if (t.hovered) Fill(place, Ink(0.08f), S(7));
  Symbol(Icon::Menu, place.Center(), 15, Ink(ink::kBody * Dim(t)), Weight::Medium);
  if (t) ui.menus.Open(Commands(ui).Menu(), place);
}

void Window::SidebarHead(const Box& box) {
  MenuButton(box.x + S(10));
  const Box place{box.Right() - S(10 + 30), Snap(S(kBar) / 2 - S(15)), S(30), S(30)};
  const Touch t = Press("sidebar", place);
  Hint("Hide Sidebar");
  if (t.hovered) Fill(place, Ink(0.08f), S(7));
  Symbol(Icon::Sidebar, place.Center(), 16, Ink(ink::kBody * Dim(t)), Weight::Medium);
  if (t) sidebarOpen_ = false;
}

void Window::Sidebar(const Box& box) {
  using Kind = Shell::Section::Kind;
  Shell& shell = ui.shell;
  const Layer layer("##sidebar", box);
  Fill(box, kSidebar);
  Fill({box.Right() - 1, box.y, 1, box.h}, Ink(ink::kHairline));
  {
    // Its edge can be dragged.
    const Touch t = Press("edge", {box.Right() - S(5), box.y, S(5), box.h});
    if (t.hovered || t.held) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if (t.held) sidebar_ = std::clamp(ImGui::GetIO().MousePos.x / Scale(), 190.0f, 280.0f);
  }
  if (!shell.fullPlayerOpen) CollectPresses(&grip_.holes);
  SidebarHead(box);
  CollectPresses(nullptr);

  const bool notice = update::GetState() == update::State::Ready;
  const float foot = S(20 * 1.193f + 20) + (notice ? S(24) : 0);
  const Box view{box.x, S(kBar), box.w - 1, box.h - S(kBar) - foot};
  {
    const Clip clip(view);
    Flow flow{box.x + S(10), view.y + S(8) - ScrollDown(sidebarScroll_, view, sidebarContent_), box.w - S(20)};
    const float from = flow.y;
    bool first = true;
    const auto place = [&] {
      if (!first) flow.Gap(2);
      first = false;
    };
    const auto row = [&](Kind kind, Icon icon) {
      place();
      const Shell::Section section{kind, {}};
      if (SidebarRow(section.Title(), flow.Take(S(28)), section.Title(), shell.Current() == section, [&](const Box& at) { Symbol(icon, at.Center(), 13, Accent()); })) shell.Show(section);
    };
    const auto heading = [&](const char* title) {
      place();
      flow.Gap(18);
      const Box line = flow.Take(type::LineHeight(font::Caption()));
      Text({line.x + S(10), line.y}, Ink(ink::kMuted), title, font::Caption());
      flow.Gap(4);
      return line;
    };
    row(Kind::Search, Icon::Magnifier);
    row(Kind::Home, Icon::HouseFill);
    row(Kind::Explore, Icon::GridFill);
    heading("Library");
    row(Kind::Liked, Icon::HeartFill);
    row(Kind::Recent, Icon::ClockFill);
    row(Kind::Albums, Icon::StackFill);
    row(Kind::Artists, Icon::Mic);
    const Box line = heading("Playlists");
    const Box plus{line.Right() - S(6 + 22), Snap(line.Center().y - S(11)), S(22), S(22)};
    const bool open = app_.playlists.IsOpen();
    const Touch add = Press("new playlist", plus, open);
    Hint("New Playlist");
    Symbol(Icon::Plus, plus.Center(), 12, Ink(ink::kSecondary * (open ? 1 : 0.5f) * Dim(add)), Weight::Semibold);
    if (add) ui.dialogs.NewPlaylist();

    for (const Playlist& playlist : app_.playlists.Playlists()) {
      place();
      const Box at = flow.Take(S(28));
      if (!Seen(at)) continue;
      const Shell::Section section = Shell::Section::Of(playlist.id);
      if (SidebarRow(playlist.id.Str().c_str(), at, playlist.name, shell.Current() == section, [&](const Box& art) { PlaylistArt(ui, playlist, art, S(4)); })) shell.Show(section);
      if (!RightClicked(at)) continue;
      MenuItem play, rename, remove;
      play.title = "Play";
      play.enabled = !playlist.entries.empty();
      play.act = [this, id = playlist.id] {
        if (const Playlist* p = app_.playlists.Find(id)) app_.player.Play(p->Songs(), 0);
      };
      rename.title = "Rename…";
      rename.act = [this, id = playlist.id] { ui.dialogs.RenamePlaylist(app_, id); };
      remove.title = "Delete Playlist…";
      remove.destructive = true;
      remove.act = [this, id = playlist.id] { ui.dialogs.DeletePlaylist(app_, id); };
      ui.menus.Open({play, rename, MenuItem::Line(), remove});
    }
    if (app_.playlists.IsLoaded() && app_.playlists.Playlists().empty()) {
      place();
      flow.Gap(4);
      const Style none = Sys(12);
      Text({flow.x + S(10), flow.y}, Ink(ink::kFaint), "No playlists yet", none);
      flow.y += type::LineHeight(none) + S(4);
    }
    sidebarContent_ = flow.y - from + S(8 + 8);
    ScrollBar(sidebarScroll_, "bar", view, sidebarContent_);
  }

  if (notice) UpdateNotice({box.x + S(20), box.h - foot, box.w - S(40), S(24)});
  const Group group;
  const Box line{box.x + S(20), box.h - S(10 + 20 * 1.193f), box.w - S(40), S(20 * 1.193f)};
  const float logo = Logotype({line.x, Snap(line.y)}, 20);
  SyncStatus(ui, line.Right(), line.Center().y, line.w - logo - S(8));
  group.Fade(0.7f);
}

void Window::UpdateNotice(const Box& box) {
  const Touch t = Press("update", box);
  Hint("Install the update and reopen som");
  Fill(Box::Around({box.x + S(3), box.Center().y}, S(6), S(6)), Accent(), S(3));
  TextIn({box.x + S(13), box.y, box.w - S(13), box.h}, Ink(ink::kStrong * Dim(t)), "som " + update::AvailableVersion() + " is ready · Restart", Sys(12, Weight::Medium));
  if (!t) return;
  update::RelaunchAfterInstall();
  ui.host.close();
}

// --- Over the page ----------------------------------------------------------------------------------

void Window::WindowButtons(const Box& window) {
  const Box box{window.Right() - S(kButton * 3), 0, S(kButton * 3), S(kBar)};
  const Layer layer("##buttons", box);
  float x = box.x;
  const auto button = [&](const char* id, Icon icon, const std::function<void()>& act, bool close = false) {
    const Box place{x, 0, S(kButton), box.h};
    x += place.w;
    const Touch t = Press(id, place);
    if (t.hovered) Fill(place, close ? Hex(0xC42B1C, t.held ? 0.8f : 1) : Ink(t.held ? 0.06f : 0.1f));
    Symbol(icon, place.Center(), 10, Ink(t.hovered ? 1 : ink::kStrong));
    if (t && act) act();
  };
  const bool restore = ui.host.maximized || ui.host.fullScreen;
  button("minimize", Icon::Minimize, ui.host.minimize);
  button("maximize", restore ? Icon::Restore : Icon::Maximize, ui.host.fullScreen ? ui.host.toggleFullScreen : ui.host.toggleMaximize);
  button("close", Icon::Close, ui.host.close, true);
  grip_.holes.push_back(box);
}

void Window::Closing() {
  settings_.Closed(ui);
  app_.SaveSettingsNow();
}

void Window::Sheets(const Box& window) {
  const float shown = settingsShown_.To(ui.settingsOpen ? 1.0f : 0.0f, Curve::EaseOut, 0.16f);
  if (shown > 0) {
    const Sheet sheet("##settings", window);
    const bool front = !ui.dialogs.IsOpen() && !ui.menus.IsOpen();
    ImGui::BeginDisabled(!ui.settingsOpen || !front);
    Fill(window, Black(0.45f * shown));
    const Group group;
    settings_.Draw(ui, window);
    group.Scale(window.Center(), 0.97f + 0.03f * shown);
    group.Fade(shown);
    ImGui::EndDisabled();
  } else if (!ui.settingsOpen) settings_.Closed(ui);
  ui.dialogs.Draw(app_);
  ui.menus.Draw();
  if (ui.menus.IsOpen()) grip_.band.h = 0; // a click there closes it
  else if (ui.settingsOpen || ui.dialogs.IsOpen()) grip_ = {{0, 0, window.w, S(24)}, {{window.Right() - S(kButton * 3), 0, S(kButton * 3), S(kBar)}}};
}

void Window::Notices::Show(const std::string& text, double seconds) {
  if (text.empty()) return;
  message_ = text;
  until_ = Now() + seconds;
}
void Window::Notices::Draw(const AppModel& app, const Box& window) {
  if (app.player.ErrorSerial() != error_) {
    error_ = app.player.ErrorSerial();
    Show(app.player.Error(), 6);
  }
  if (app.GetNotice().serial != notice_) {
    notice_ = app.GetNotice().serial;
    Show(app.GetNotice().message, 2.5);
  }
  const bool open = Now() < until_;
  if (open) WakeIn(until_ - Now());
  const float shown = shown_.To(open ? 1.0f : 0.0f, Curve::EaseOut, 0.25f);
  if (shown <= 0) return;
  const Style style = font::Body(0);
  const ImVec2 words = Measure(message_, style, window.w - S(80));
  const Box box{Snap(window.Center().x - words.x / 2 - S(20)), Snap(window.Bottom() - S(96) - words.y - S(24)), words.x + S(40), words.y + S(24)};
  const Group group;
  Shadow(box, S(radius::kCard), S(12), S(4), Black(0.5f));
  Fill(box, kSurface2, S(radius::kCard));
  Border(box, Ink(0.12f), S(radius::kCard));
  Text({box.x + S(20), box.y + S(12)}, Ink(0.9f), message_, style, words.x + 1);
  group.Move({0, box.h * (1 - shown)});
  group.Fade(shown);
}

} // namespace som::ui
