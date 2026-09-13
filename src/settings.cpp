#include "settings.h"
#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <string>

namespace som {
namespace {

std::wstring SettingsPath(bool create) {
  PWSTR appData = nullptr;
  std::wstring dir;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appData))) dir = std::wstring(appData) + L"\\som";
  CoTaskMemFree(appData);
  if (dir.empty()) return {};
  if (create) CreateDirectoryW(dir.c_str(), nullptr);
  return dir + L"\\settings.ini";
}

} // namespace

Settings LoadSettings() {
  Settings s;
  const std::wstring path = SettingsPath(false);
  if (path.empty()) return s;
  wchar_t buf[64];
  GetPrivateProfileStringW(L"player", L"volume", L"0.8", buf, 64, path.c_str());
  s.volume = std::clamp(static_cast<float>(_wtof(buf)), 0.0f, 1.0f);
  return s;
}

void SaveSettings(const Settings& s) {
  const std::wstring path = SettingsPath(true);
  if (path.empty()) return;
  WritePrivateProfileStringW(L"player", L"volume", std::to_wstring(s.volume).c_str(), path.c_str());
}

} // namespace som
