#include "files.h"
#include <windows.h>
#include <shlobj.h>
#include <atomic>

namespace som::files {
namespace {

std::wstring g_profile;

std::wstring Known(REFKNOWNFOLDERID id) {
  PWSTR raw = nullptr;
  std::wstring path;
  if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &raw))) path = raw;
  CoTaskMemFree(raw);
  return path;
}

const std::wstring& Profile() {
  static const bool read = [] {
    if (!g_profile.empty()) return true;
    wchar_t buf[1024];
    const DWORD n = GetEnvironmentVariableW(L"SOM_PROFILE_DIR", buf, (DWORD)std::size(buf));
    if (n > 0 && n < std::size(buf)) g_profile = buf;
    return true;
  }();
  (void)read;
  return g_profile;
}

std::wstring Folder(REFKNOWNFOLDERID id, const wchar_t* inProfile) {
  std::wstring base = Profile();
  if (!base.empty()) base += inProfile;
  else base = Known(id);
  if (base.empty()) return {};
  base += L"\\som";
  MakeFolder(base);
  return base;
}

} // namespace

void SetProfile(const std::wstring& folder) {
  Profile();
  g_profile = folder;
}

std::wstring Roaming() { return Folder(FOLDERID_RoamingAppData, L"\\Roaming"); }
std::wstring Local() { return Folder(FOLDERID_LocalAppData, L"\\Local"); }

bool MakeFolder(const std::wstring& path) {
  if (path.empty()) return false;
  const DWORD attributes = GetFileAttributesW(path.c_str());
  if (attributes != INVALID_FILE_ATTRIBUTES) return (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
  const size_t slash = path.find_last_of(L"\\/");
  if (slash != std::wstring::npos && slash > 2 && !MakeFolder(path.substr(0, slash))) return false;
  return CreateDirectoryW(path.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}

std::optional<std::string> Read(const std::wstring& path) {
  if (path.empty()) return std::nullopt;
  HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                            OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
  if (file == INVALID_HANDLE_VALUE) return std::nullopt;
  std::optional<std::string> result;
  LARGE_INTEGER size{};
  if (GetFileSizeEx(file, &size) && size.QuadPart >= 0 && size.QuadPart < (1ll << 30)) {
    std::string data((size_t)size.QuadPart, '\0');
    size_t at = 0;
    DWORD read = 0;
    while (at < data.size() && ReadFile(file, data.data() + at, (DWORD)(data.size() - at), &read, nullptr) && read > 0) at += read;
    if (at == data.size()) result = std::move(data);
  }
  CloseHandle(file);
  return result;
}

bool Write(const std::wstring& path, std::string_view data) {
  if (path.empty()) return false;
  static std::atomic<unsigned> serial{0};
  const std::wstring temp = path + L"." + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++serial) + L".tmp";
  HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return false;
  bool ok = true;
  size_t at = 0;
  while (ok && at < data.size()) {
    DWORD written = 0;
    ok = WriteFile(file, data.data() + at, (DWORD)std::min<size_t>(data.size() - at, 1u << 30), &written, nullptr) && written > 0;
    at += written;
  }
  ok = FlushFileBuffers(file) && ok;
  CloseHandle(file);
  ok = ok && MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
  if (!ok) DeleteFileW(temp.c_str());
  return ok;
}

bool Remove(const std::wstring& path) {
  if (DeleteFileW(path.c_str())) return true;
  const DWORD error = GetLastError();
  return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

} // namespace som::files
