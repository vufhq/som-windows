#include "update.h"
#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <memory>
#include "json.h"
#include "net.h"
#include "util.h"

namespace som::update {
namespace {

constexpr ULONGLONG kFirstCheckMs = 8'000;
constexpr ULONGLONG kRecheckMs = 6ull * 60 * 60 * 1000;
constexpr ULONGLONG kRetryMs = 30ull * 60 * 1000; // after an automatic check fails (often: offline at launch)
constexpr size_t kMaxInstallerBytes = 200u << 20;

State g_state = State::Idle;
bool g_manual = false, g_available = false, g_relaunch = false;
ULONGLONG g_changedAt = 0, g_nextCheck = 0;
Manifest g_manifest;
std::wstring g_installer; // verified, waiting to run at exit

void Set(State s) {
  g_state = s;
  g_changedAt = GetTickCount64();
}

std::string Env(const char* name) {
  char buf[2048];
  size_t n = 0;
  if (getenv_s(&n, buf, sizeof buf, name) == 0 && n > 1) return buf;
  return {};
}

std::string ManifestUrl() {
  const std::string custom = Env("SOM_UPDATE_URL");
  return custom.empty() ? "https://som.vufh.dev/desktop/latest.json" : custom;
}

std::wstring UpdateDir(bool create) {
  PWSTR local = nullptr;
  std::wstring dir;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) dir = std::wstring(local) + L"\\som";
  CoTaskMemFree(local);
  if (dir.empty()) return {};
  if (create) CreateDirectoryW(dir.c_str(), nullptr);
  dir += L"\\updates";
  if (create) CreateDirectoryW(dir.c_str(), nullptr);
  return dir;
}

// The installer records its destination; a copy of som.exe running from anywhere else is a build.
bool Installed() {
  wchar_t dir[MAX_PATH * 2] = {};
  DWORD size = sizeof dir;
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\som", L"InstallDir", RRF_RT_REG_SZ, nullptr, dir, &size) != ERROR_SUCCESS)
    return false;
  std::wstring recorded = dir;
  while (!recorded.empty() && (recorded.back() == L'\\' || recorded.back() == L'/')) recorded.pop_back();
  return _wcsicmp(recorded.c_str(), ExeDir().c_str()) == 0;
}

bool AllowedUrl(std::string_view url) {
  if (url.rfind("https://", 0) == 0) return url.size() > 8;
  for (const char* local : {"http://127.0.0.1:", "http://127.0.0.1/", "http://localhost:", "http://localhost/"})
    if (url.rfind(local, 0) == 0) return true;
  return false;
}

std::string Sha256Hex(const std::string& data) {
  BCRYPT_ALG_HANDLE alg = nullptr;
  BCRYPT_HASH_HANDLE hash = nullptr;
  unsigned char digest[32];
  std::string hex;
  if (BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0)) &&
      BCRYPT_SUCCESS(BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0)) &&
      BCRYPT_SUCCESS(BCryptHashData(hash, (PUCHAR)data.data(), (ULONG)data.size(), 0)) &&
      BCRYPT_SUCCESS(BCryptFinishHash(hash, digest, sizeof digest, 0))) {
    static const char kHex[] = "0123456789abcdef";
    for (unsigned char b : digest) { hex += kHex[b >> 4]; hex += kHex[b & 15]; }
  }
  if (hash) BCryptDestroyHash(hash);
  if (alg) BCryptCloseAlgorithmProvider(alg, 0);
  return hex;
}

bool WriteAll(const std::wstring& path, const std::string& data) {
  HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return false;
  DWORD written = 0;
  const bool ok = WriteFile(file, data.data(), (DWORD)data.size(), &written, nullptr) && written == data.size();
  CloseHandle(file);
  if (!ok) DeleteFileW(path.c_str());
  return ok;
}

void Download() {
  Set(State::Downloading);
  const std::wstring dir = UpdateDir(true);
  if (dir.empty()) { Set(State::Failed); return; }
  const std::wstring path = dir + L"\\som-setup-" + Widen(g_manifest.version) + L".exe";
  auto verified = std::make_shared<bool>(false);
  net::Get(g_manifest.url,
           [path, verified](net::Response&) {
             if (!*verified) { Set(State::Failed); return; }
             g_installer = path;
             Set(State::Ready);
           },
           // Hash and save on the worker thread; the installer is a few megabytes at most.
           [path, verified, expected = g_manifest.sha256](net::Response& r) {
             if (r.status == 200 && !r.body.empty() && r.body.size() <= kMaxInstallerBytes && Sha256Hex(r.body) == expected)
               *verified = WriteAll(path, r.body);
             r.body.clear();
           }, net::Client::Download);
}

} // namespace

bool ParseManifest(std::string_view text, Manifest& out) {
  if (text.rfind("\xEF\xBB\xBF", 0) == 0) text.remove_prefix(3);
  bool ok = false;
  const json::Value root = json::Value::Parse(text, &ok);
  if (!ok) return false;
  Manifest m{root["version"].Str(), root["url"].Str(), root["sha256"].Str(), root["notes"].Str()};
  for (char& c : m.sha256) c = (char)std::tolower((unsigned char)c);
  const bool hashOk = m.sha256.size() == 64 && std::all_of(m.sha256.begin(), m.sha256.end(), [](char c) { return std::isxdigit((unsigned char)c); });
  const bool versionOk = !m.version.empty() && std::isdigit((unsigned char)m.version[0]) &&
                         std::all_of(m.version.begin(), m.version.end(), [](char c) { return std::isdigit((unsigned char)c) || c == '.'; });
  if (!hashOk || !versionOk || !AllowedUrl(m.url)) return false;
  out = std::move(m);
  return true;
}

int CompareVersions(std::string_view a, std::string_view b) {
  while (!a.empty() || !b.empty()) {
    const auto take = [](std::string_view& s) {
      long long n = 0;
      size_t i = 0;
      while (i < s.size() && std::isdigit((unsigned char)s[i])) n = std::min(n * 10 + (s[i++] - '0'), 1'000'000'000LL);
      const size_t dot = s.find('.', i);
      s = dot == std::string_view::npos ? std::string_view{} : s.substr(dot + 1);
      return n;
    };
    const long long x = take(a), y = take(b);
    if (x != y) return x < y ? -1 : 1;
  }
  return 0;
}

void Init(bool automatic) {
  g_available = Installed() || !Env("SOM_UPDATE_URL").empty();
  // An installer that already ran (or failed to) has no further use.
  const std::wstring dir = UpdateDir(false);
  WIN32_FIND_DATAW found;
  HANDLE find = dir.empty() ? INVALID_HANDLE_VALUE : FindFirstFileW((dir + L"\\*.exe").c_str(), &found);
  if (find != INVALID_HANDLE_VALUE) {
    do DeleteFileW((dir + L"\\" + found.cFileName).c_str());
    while (FindNextFileW(find, &found));
    FindClose(find);
  }
  g_nextCheck = g_available && automatic ? GetTickCount64() + kFirstCheckMs : 0;
}

void SetAutomatic(bool automatic) {
  if (!automatic) g_nextCheck = 0;
  else if (g_available && !g_nextCheck) g_nextCheck = GetTickCount64() + kFirstCheckMs;
}

bool Available() { return g_available; }

void Tick() {
  if (!g_nextCheck || GetTickCount64() < g_nextCheck) return;
  g_nextCheck = GetTickCount64() + kRecheckMs;
  Check(false);
}

void Check(bool manual) {
  if (!g_available || g_state == State::Ready) return;
  if (g_state == State::Checking || g_state == State::Downloading) {
    g_manual = g_manual || manual;
    return;
  }
  g_manual = manual;
  Set(State::Checking);
  net::Get(ManifestUrl(), [](net::Response& r) {
    Manifest m;
    if (r.status != 200 || !ParseManifest(r.body, m)) {
      Set(State::Failed);
      if (g_nextCheck) g_nextCheck = std::min(g_nextCheck, GetTickCount64() + kRetryMs);
      return;
    }
    if (CompareVersions(m.version, SOM_VERSION) <= 0) { Set(State::UpToDate); return; }
    g_manifest = std::move(m);
    Download();
  }, {}, net::Client::Download); // never from the cache: a new version should be seen the same day
}

State GetState() { return g_state; }
bool LastCheckManual() { return g_manual; }
double StateAge() { return (GetTickCount64() - g_changedAt) / 1000.0; }
const std::string& AvailableVersion() { return g_manifest.version; }

void RelaunchAfterInstall() { g_relaunch = true; }

void RunPendingInstaller() {
  if (g_state != State::Ready || g_installer.empty()) return;
  // The installer is per-user (no elevation). It closes any som still running, installs over
  // this copy, and with /RELAUNCH opens the new version.
  SHELLEXECUTEINFOW info{sizeof info};
  info.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
  info.lpVerb = L"open";
  info.lpFile = g_installer.c_str();
  info.lpParameters = g_relaunch ? L"/S /RELAUNCH" : L"/S";
  info.nShow = SW_HIDE;
  ShellExecuteExW(&info);
  g_installer.clear();
  Set(State::Idle);
}

} // namespace som::update
