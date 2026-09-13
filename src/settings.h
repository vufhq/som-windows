#pragma once
#include <vector>

namespace som {

// Per-user preferences, kept in %APPDATA%\som\settings.ini.
struct Settings {
  float volume = 0.8f;
  int index = 0;
  std::vector<int> liked;
};

Settings LoadSettings();
void SaveSettings(const Settings& settings);

} // namespace som
