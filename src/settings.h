#pragma once
#include <string>

namespace som {

// Per-user preferences, kept in %APPDATA%\som\settings.ini. (Liked and recent songs live in
// library.json; see library.h.)
struct Settings {
  float volume = 0.8f;
  std::string user; // last signed-in account, used to prefill the login form
  bool autoUpdate = true; // [update] automatic=0 stops background update checks
  std::string accent = "white"; // [appearance] accent=, one of theme::kAccents
};

Settings LoadSettings();
void SaveSettings(const Settings& settings);

} // namespace som
