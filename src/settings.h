#pragma once

namespace som {

// Per-user preferences, kept in %APPDATA%\som\settings.ini. (Liked and recent songs live in
// library.json; see library.h.)
struct Settings {
  float volume = 0.8f;
};

Settings LoadSettings();
void SaveSettings(const Settings& settings);

} // namespace som
