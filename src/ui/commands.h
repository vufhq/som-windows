#pragma once
#include <string>
#include <vector>
#include "ui.h"

// What the Mac app has in its menu bar: every command with its shortcut, in one list, so that the menu in the
// title bar shows just what the keys do.
namespace som::ui {

class Commands {
public:
  enum class Act {
    NewPlaylist, Search,
    Home, Explore, SearchPage, Liked, Recent, Albums, Artists, Lyrics, FullPlayer, UpNext, FullScreen, Back, Forward,
    Play, Next, Previous, SkipForward, SkipBack, Like, Shuffle, Repeat, VolumeUp, VolumeDown, Mute,
    Settings,
  };

  explicit Commands(Ui& ui) : ui_(ui) {}
  // Does what the keys and the mouse's side buttons pressed since the last frame stand for. Not while a menu or
  // a question is open, and only Ctrl+F and Esc while something is being typed.
  void Keys();
  std::vector<MenuItem> Menu() const;

  std::string Title(Act act) const;
  bool Enabled(Act act) const;
  bool Checked(Act act) const { return act == Act::Shuffle && ui_.app.player.Shuffle(); }
  void Do(Act act);
  static std::string Shortcut(Act act); // "Ctrl+Shift+L"; empty when it has none

private:
  void Escape();
  void Open(Shell::Section::Kind section);
  Ui& ui_;
};

} // namespace som::ui
