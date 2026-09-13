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
  std::wstring path = SettingsPath(false);
  if (path.empty()) return s;
  wchar_t buf[512];
  GetPrivateProfileStringW(L"player", L"volume", L"0.8", buf, 512, path.c_str());
  s.volume = std::clamp(static_cast<float>(_wtof(buf)), 0.0f, 1.0f);
  s.index = GetPrivateProfileIntW(L"player", L"index", 0, path.c_str());
  GetPrivateProfileStringW(L"player", L"liked", L"", buf, 512, path.c_str());
  for (wchar_t* p = buf; *p;) {
    wchar_t* end;
    long v = wcstol(p, &end, 10);
    if (end == p) break;
    s.liked.push_back(static_cast<int>(v));
    p = *end == L',' ? end + 1 : end;
  }
  return s;
}

void SaveSettings(const Settings& s) {
  std::wstring path = SettingsPath(true);
  if (path.empty()) return;
  std::wstring liked;
  for (size_t i = 0; i < s.liked.size(); ++i) liked += (i ? L"," : L"") + std::to_wstring(s.liked[i]);
  WritePrivateProfileStringW(L"player", L"volume", std::to_wstring(s.volume).c_str(), path.c_str());
  WritePrivateProfileStringW(L"player", L"index", std::to_wstring(s.index).c_str(), path.c_str());
  WritePrivateProfileStringW(L"player", L"liked", liked.c_str(), path.c_str());
}

} // namespace som
