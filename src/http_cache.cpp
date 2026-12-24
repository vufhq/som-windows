#include "http_cache.h"
#include <windows.h>
#include <winhttp.h>
#include <algorithm>
#include <atomic>
#include <charconv>
#include <ctime>
#include "files.h"
#include "json.h"
#include "util.h"

namespace som::net::cache {
namespace {

constexpr unsigned long long kMaxBytes = 128ull << 20;
constexpr size_t kMaxEntry = 8u << 20;

std::wstring Folder() {
  static const std::wstring folder = [] {
    std::wstring f = files::Local();
    if (!f.empty()) f += L"\\cache";
    return f;
  }();
  return files::MakeFolder(folder) ? folder : std::wstring();
}

std::wstring Path(const std::string& key) {
  const std::wstring folder = Folder();
  return folder.empty() ? folder : folder + L"\\" + Widen(key);
}

std::string Find(const Headers& headers, std::string_view name) {
  for (const auto& [key, value] : headers)
    if (key.size() == name.size() && _strnicmp(key.data(), name.data(), name.size()) == 0) return value;
  return {};
}

double Seconds(const std::string& httpDate) {
  SYSTEMTIME st{};
  FILETIME ft{};
  if (httpDate.empty() || !WinHttpTimeToSystemTime(Widen(httpDate).c_str(), &st) || !SystemTimeToFileTime(&st, &ft)) return -1;
  const ULARGE_INTEGER t{{ft.dwLowDateTime, ft.dwHighDateTime}};
  return t.QuadPart / 1e7 - 11644473600.0;
}

void Save(const std::string& key, const std::string& etag, const std::string& modified, double lifetime, const std::string& body) {
  json::Value head = json::Value::Object();
  head.Set("expires", (double)std::time(nullptr) + lifetime).Set("etag", etag).Set("modified", modified);
  files::Write(Path(key), json::Write(head) + "\n" + body);
  static std::atomic<int> stores{0};
  if (stores++ % 200 == 0) Trim(kMaxBytes); // on the first of a session, then now and again
}

} // namespace

std::string Key(const std::string& url) {
  // 128 bits of FNV-1a: two URLs sharing a file is not a practical concern.
  uint64_t a = 0xcbf29ce484222325ull, b = 0x84222325cbf29ce4ull;
  for (unsigned char c : url) {
    a = (a ^ c) * 0x100000001b3ull;
    b = (b ^ c ^ (a >> 32)) * 0x100000001b3ull;
  }
  char text[33];
  snprintf(text, sizeof text, "%016llx%016llx", (unsigned long long)a, (unsigned long long)b);
  return text;
}

double Lifetime(const Headers& headers) {
  std::string control = Find(headers, "Cache-Control");
  std::transform(control.begin(), control.end(), control.begin(), [](unsigned char c) { return (char)std::tolower(c); });
  if (control.find("no-store") != std::string::npos) return -1;
  if (control.find("no-cache") != std::string::npos) return 0;
  double age = 0;
  if (const std::string text = Find(headers, "Age"); !text.empty()) std::from_chars(text.data(), text.data() + text.size(), age);
  for (size_t at = control.find("max-age="); at != std::string::npos; at = control.find("max-age=", at + 1)) {
    double seconds = 0;
    const char* first = control.data() + at + 8;
    if (std::from_chars(first, control.data() + control.size(), seconds).ec == std::errc()) return std::max(0.0, seconds - age);
  }
  const double date = Seconds(Find(headers, "Date")), expires = Seconds(Find(headers, "Expires"));
  if (expires >= 0) return std::max(0.0, expires - (date >= 0 ? date : (double)std::time(nullptr)));
  // Neither said: a tenth of how long it had gone unchanged, as HTTP suggests.
  const double modified = Seconds(Find(headers, "Last-Modified"));
  return modified >= 0 && date > modified ? std::min((date - modified) / 10, 7.0 * 86400) : 0;
}

std::optional<Entry> Load(const std::string& key) {
  auto data = files::Read(Path(key));
  if (!data) return std::nullopt;
  const size_t line = data->find('\n');
  if (line == std::string::npos) return std::nullopt;
  bool ok = false;
  const json::Value head = json::Value::Parse(std::string_view(*data).substr(0, line), &ok);
  if (!ok) return std::nullopt;
  Entry e;
  e.fresh = head["expires"].Num() > (double)std::time(nullptr);
  e.etag = head["etag"].Str();
  e.modified = head["modified"].Str();
  e.body = data->substr(line + 1);
  return e;
}

void Store(const std::string& key, const Headers& headers, const std::string& body) {
  const double lifetime = Lifetime(headers);
  const std::string etag = Find(headers, "ETag"), modified = Find(headers, "Last-Modified");
  const std::string vary = Find(headers, "Vary");
  if (lifetime < 0 || vary == "*" || body.size() > kMaxEntry || (lifetime == 0 && etag.empty() && modified.empty())) return;
  Save(key, etag, modified, lifetime, body);
}

void Refresh(const std::string& key, const Entry& entry, const Headers& headers) {
  Save(key, entry.etag, entry.modified, std::max(0.0, Lifetime(headers)), entry.body);
}

void Trim(unsigned long long maxBytes) {
  const std::wstring folder = Folder();
  if (folder.empty()) return;
  struct File { std::wstring name; unsigned long long size, written; };
  std::vector<File> found;
  unsigned long long total = 0;
  WIN32_FIND_DATAW data;
  HANDLE find = FindFirstFileW((folder + L"\\*").c_str(), &data);
  if (find == INVALID_HANDLE_VALUE) return;
  do {
    if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
    const auto join = [](DWORD high, DWORD low) { return ((unsigned long long)high << 32) | low; };
    found.push_back({data.cFileName, join(data.nFileSizeHigh, data.nFileSizeLow),
                     join(data.ftLastWriteTime.dwHighDateTime, data.ftLastWriteTime.dwLowDateTime)});
    total += found.back().size;
  } while (FindNextFileW(find, &data));
  FindClose(find);
  if (total <= maxBytes) return;
  std::sort(found.begin(), found.end(), [](const File& a, const File& b) { return a.written < b.written; });
  for (const File& file : found) {
    if (total <= maxBytes * 3 / 4) break;
    if (files::Remove(folder + L"\\" + file.name)) total -= file.size;
  }
}

} // namespace som::net::cache
