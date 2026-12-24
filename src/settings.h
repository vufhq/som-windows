#pragma once
#include <optional>
#include <string>

namespace som {

// Preferences, in %APPDATA%\som\settings.ini. The music server's key and access token are secrets
// (see secrets.h) and never written here.
struct Settings {
  float volume = 0.8f;
  bool autoplay = true;           // when the queue runs out, keep playing similar songs
  std::string libraryServer;      // the music server at home, such as http://<server-ip>:4533
  std::string libraryAwayServer;  // its https:// address for everywhere else
  std::string accent = "white";   // one of theme::kAccents
  std::string email;              // of the last sign-in, to fill in the form
  bool autoUpdate = true;
  // Where the window was when som last closed, as macOS keeps it: its corner on the screen, and its size in points.
  struct Place {
    int x = 0, y = 0, width = 0, height = 0;
    bool maximized = false;
    bool operator==(const Place&) const = default;
  };
  std::optional<Place> window;
};

Settings LoadSettings();
// Leaves any line it doesn't know as it was.
void SaveSettings(const Settings& settings);

} // namespace som
