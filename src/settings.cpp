#include "settings.h"
#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <string>
#include "util.h"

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
  GetPrivateProfileStringW(L"account", L"user", L"", buf, 64, path.c_str());
  char narrow[64] = "";
  WideCharToMultiByte(CP_UTF8, 0, buf, -1, narrow, sizeof narrow, nullptr, nullptr);
  s.user = narrow;
  s.autoUpdate = GetPrivateProfileIntW(L"update", L"automatic", 1, path.c_str()) != 0;
  GetPrivateProfileStringW(L"appearance", L"accent", L"white", buf, 64, path.c_str());
  s.accent = Narrow(buf);
  return s;
}

void SaveSettings(const Settings& s) {
  const std::wstring path = SettingsPath(true);
  if (path.empty()) return;
  WritePrivateProfileStringW(L"player", L"volume", std::to_wstring(s.volume).c_str(), path.c_str());
  WritePrivateProfileStringW(L"account", L"user", std::wstring(s.user.begin(), s.user.end()).c_str(), path.c_str());
  WritePrivateProfileStringW(L"update", L"automatic", s.autoUpdate ? L"1" : L"0", path.c_str());
  WritePrivateProfileStringW(L"appearance", L"accent", Widen(s.accent).c_str(), path.c_str());
}

} // namespace som
