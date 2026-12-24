#include "commands.h"
#include <utility>

namespace som::ui {
namespace {

using Act = Commands::Act;
using Kind = Shell::Section::Kind;

struct Key {
  Act act;
  ImGuiKeyChord chord;
  bool repeats = false; // while it is held
  bool shown = true;    // in the menu: the first of those that do the same
};

// Never Ctrl+Alt, which is AltGr on many keyboards.
constexpr Key kKeys[] = {
  {Act::NewPlaylist, ImGuiMod_Ctrl | ImGuiKey_N},
  {Act::Search, ImGuiMod_Ctrl | ImGuiKey_F},
  {Act::Home, ImGuiMod_Ctrl | ImGuiKey_1},
  {Act::Explore, ImGuiMod_Ctrl | ImGuiKey_2},
  {Act::SearchPage, ImGuiMod_Ctrl | ImGuiKey_3},
  {Act::Liked, ImGuiMod_Ctrl | ImGuiKey_4},
  {Act::Recent, ImGuiMod_Ctrl | ImGuiKey_5},
  {Act::Albums, ImGuiMod_Ctrl | ImGuiKey_6},
  {Act::Artists, ImGuiMod_Ctrl | ImGuiKey_7},
  {Act::Lyrics, ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_L},
  {Act::FullPlayer, ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_F},
  {Act::UpNext, ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_U},
  {Act::FullScreen, ImGuiKey_F11},
  {Act::Back, ImGuiMod_Alt | ImGuiKey_LeftArrow},
  {Act::Forward, ImGuiMod_Alt | ImGuiKey_RightArrow},
  {Act::Play, ImGuiKey_Space},
  {Act::Next, ImGuiMod_Ctrl | ImGuiKey_RightArrow},
  {Act::Previous, ImGuiMod_Ctrl | ImGuiKey_LeftArrow},
  {Act::SkipForward, ImGuiKey_RightArrow, true},
  {Act::SkipBack, ImGuiKey_LeftArrow, true},
  {Act::Like, ImGuiMod_Ctrl | ImGuiKey_L},
  {Act::Like, ImGuiKey_L, false, false},
  {Act::Shuffle, ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S},
  {Act::Repeat, ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_R},
  {Act::VolumeUp, ImGuiMod_Ctrl | ImGuiKey_UpArrow, true},
  {Act::VolumeDown, ImGuiMod_Ctrl | ImGuiKey_DownArrow, true},
  {Act::Mute, ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_DownArrow},
  {Act::Settings, ImGuiMod_Ctrl | ImGuiKey_Comma},
};

std::optional<Kind> SectionOf(Act act) {
  switch (act) {
  case Act::Home: return Kind::Home;
  case Act::Explore: return Kind::Explore;
  case Act::Search: case Act::SearchPage: return Kind::Search;
  case Act::Liked: return Kind::Liked;
  case Act::Recent: return Kind::Recent;
  case Act::Albums: return Kind::Albums;
  case Act::Artists: return Kind::Artists;
  default: return std::nullopt;
  }
}
// Those that still work with Settings open, which on the Mac is a window of its own.
bool ForPlayback(Act act) { return act >= Act::Play && act <= Act::Mute; }

} // namespace

std::string Commands::Shortcut(Act act) {
  for (const Key& key : kKeys) {
    if (key.act != act || !key.shown) continue;
    std::string out;
    if (key.chord & ImGuiMod_Ctrl) out += "Ctrl+";
    if (key.chord & ImGuiMod_Shift) out += "Shift+";
    if (key.chord & ImGuiMod_Alt) out += "Alt+";
    switch (const auto plain = (ImGuiKey)(key.chord & ~ImGuiMod_Mask_)) {
    case ImGuiKey_LeftArrow: return out + "\u2190";
    case ImGuiKey_RightArrow: return out + "\u2192";
    case ImGuiKey_UpArrow: return out + "\u2191";
    case ImGuiKey_DownArrow: return out + "\u2193";
    case ImGuiKey_Comma: return out + ",";
    default: return out + ImGui::GetKeyName(plain);
    }
  }
  return "";
}

std::string Commands::Title(Act act) const {
  const Player& player = ui_.app.player;
  switch (act) {
  case Act::NewPlaylist: return "New Playlist";
  case Act::Search: return "Search";
  case Act::Lyrics: return "Lyrics";
  case Act::FullPlayer: return ui_.shell.fullPlayerOpen ? "Close Full Player" : "Full Player";
  case Act::UpNext: return "Up Next";
  case Act::FullScreen: return ui_.host.fullScreen ? "Exit Full Screen" : "Enter Full Screen";
  case Act::Back: return "Back";
  case Act::Forward: return "Forward";
  case Act::Play: return player.ShowPlaying() ? "Pause" : "Play";
  case Act::Next: return "Next Song";
  case Act::Previous: return "Previous Song";
  case Act::SkipForward: return "Skip Forward 5 Seconds";
  case Act::SkipBack: return "Skip Back 5 Seconds";
  case Act::Like: { const Song* song = player.Current(); return song && ui_.app.IsLiked(*song) ? "Unlike Song" : "Like Song"; }
  case Act::Shuffle: return "Shuffle";
  case Act::Repeat: return player.Repeat() == Player::RepeatMode::Off ? "Repeat: Off" : player.Repeat() == Player::RepeatMode::All ? "Repeat: All" : "Repeat: One";
  case Act::VolumeUp: return "Volume Up";
  case Act::VolumeDown: return "Volume Down";
  case Act::Mute: return player.Muted() ? "Unmute" : "Mute";
  case Act::Settings: return "Settings…";
  default: return Shell::Section{*SectionOf(act), {}}.Title();
  }
}

bool Commands::Enabled(Act act) const {
  const Player& player = ui_.app.player;
  switch (act) {
  case Act::NewPlaylist: return ui_.app.playlists.IsOpen();
  case Act::FullPlayer: case Act::Play: case Act::Next: case Act::Previous: case Act::Like: return player.Current() != nullptr;
  case Act::SkipForward: case Act::SkipBack: return player.Loaded();
  case Act::Back: return ui_.shell.fullPlayerOpen || ui_.shell.CanGoBack();
  case Act::Forward: return !ui_.shell.fullPlayerOpen && ui_.shell.CanGoForward();
  default: return true;
  }
}

void Commands::Open(Kind section) {
  ui_.shell.fullPlayerOpen = false; // it would hide the page
  ui_.shell.Show(section);
}

void Commands::Do(Act act) {
  if (!Enabled(act)) return;
  Player& player = ui_.app.player;
  Shell& shell = ui_.shell;
  switch (act) {
  case Act::NewPlaylist: return ui_.dialogs.NewPlaylist();
  case Act::Search:
    Open(Kind::Search);
    ui_.focusSearch = true;
    return;
  // In the full player these change what is on its right.
  case Act::Lyrics: case Act::UpNext:
    if (shell.fullPlayerOpen) shell.fullPlayerQueue = act == Act::UpNext;
    else shell.Toggle(act == Act::UpNext ? Shell::Panel::Queue : Shell::Panel::Lyrics);
    return;
  case Act::FullPlayer: shell.fullPlayerOpen = !shell.fullPlayerOpen; return;
  case Act::FullScreen:
    if (ui_.host.fullScreen) {
      if (std::exchange(ui_.filledByPlayer, false)) shell.fullPlayerOpen = false;
    } else if (player.Current()) shell.fullPlayerOpen = ui_.filledByPlayer = true;
    if (ui_.host.toggleFullScreen) ui_.host.toggleFullScreen();
    return;
  case Act::Back:
    if (shell.fullPlayerOpen) shell.fullPlayerOpen = false;
    else shell.Back();
    return;
  case Act::Forward: return shell.Forward();
  case Act::Play: return player.Toggle();
  case Act::Next: return player.Next();
  case Act::Previous: return player.Previous();
  case Act::SkipForward: return player.Seek(player.DisplayTime() + 5);
  case Act::SkipBack: return player.Seek(player.DisplayTime() - 5);
  case Act::Like: return ui_.app.ToggleLike(Song(*player.Current()));
  case Act::Shuffle: return player.ToggleShuffle();
  case Act::Repeat: return player.CycleRepeat();
  case Act::VolumeUp: return player.SetVolume(player.Volume() + 0.05f);
  case Act::VolumeDown: return player.SetVolume(player.Volume() - 0.05f);
  case Act::Mute: return player.ToggleMute();
  case Act::Settings: ui_.settingsOpen = true; return;
  default: return Open(*SectionOf(act));
  }
}

void Commands::Escape() {
  Shell& shell = ui_.shell;
  if (shell.fullPlayerOpen) shell.fullPlayerOpen = false;
  else shell.panelOpen = false;
}

void Commands::Keys() {
  // Each of these sees to its own keys.
  if (ui_.menus.IsOpen() || ui_.dialogs.IsOpen()) return;
  const ImGuiIO& io = ImGui::GetIO();
  const bool settings = ui_.settingsOpen, typing = io.WantTextInput;
  if (!settings) {
    if (io.KeyMods == 0 && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) return Escape();
    if (ImGui::IsMouseClicked(3)) return Do(Act::Back);
    if (ImGui::IsMouseClicked(4)) return Do(Act::Forward);
  }
  for (const Key& key : kKeys) {
    if ((key.chord & ImGuiMod_Mask_) != io.KeyMods || !ImGui::IsKeyPressed((ImGuiKey)(key.chord & ~ImGuiMod_Mask_), key.repeats)) continue;
    if ((typing && key.act != Act::Search) || (settings && !ForPlayback(key.act))) continue;
    return Do(key.act);
  }
}

std::vector<MenuItem> Commands::Menu() const {
  const auto item = [this](Act act) {
    MenuItem out;
    out.title = Title(act);
    out.shortcut = Shortcut(act);
    out.enabled = Enabled(act);
    out.checked = Checked(act);
    out.act = [ui = &ui_, act] { Commands(*ui).Do(act); };
    return out;
  };
  const auto beside = [](const char* title, std::vector<MenuItem> more) {
    MenuItem out;
    out.title = title;
    out.more = std::move(more);
    return out;
  };
  const auto list = [&](std::initializer_list<std::initializer_list<Act>> groups) {
    std::vector<MenuItem> out;
    for (const auto& group : groups) {
      if (!out.empty()) out.push_back(MenuItem::Line());
      for (const Act act : group) out.push_back(item(act));
    }
    return out;
  };
  std::vector<MenuItem> out = list({{Act::NewPlaylist, Act::Search}});
  out.push_back(MenuItem::Line());
  out.push_back(beside("View", list({{Act::Home, Act::Explore, Act::SearchPage, Act::Liked, Act::Recent, Act::Albums, Act::Artists},
                                     {Act::Lyrics, Act::FullPlayer, Act::UpNext}, {Act::Back, Act::Forward}, {Act::FullScreen}})));
  out.push_back(beside("Playback", list({{Act::Play, Act::Next, Act::Previous, Act::SkipForward, Act::SkipBack},
                                         {Act::Like, Act::Shuffle, Act::Repeat}, {Act::VolumeUp, Act::VolumeDown, Act::Mute}})));
  out.push_back(MenuItem::Line());
  out.push_back(item(Act::Settings));
  return out;
}

} // namespace som::ui
