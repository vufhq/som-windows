#include "settings.h"
#include <windows.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <vector>
#include "files.h"
#include "text.h"
#include "util.h"

namespace som {
namespace {

// An .ini file as text, so it is written whole and in UTF-8. Earlier versions used the Windows calls,
// which wrote the PC's own code page; plain ASCII is the same in both.
class Ini {
public:
  explicit Ini(std::string text) {
    if (text.starts_with("\xEF\xBB\xBF")) text.erase(0, 3);
    if (text.starts_with("\xFF\xFE")) text = Narrow({reinterpret_cast<const wchar_t*>(text.data() + 2), text.size() / 2 - 1});
    for (size_t at = 0; at < text.size();) {
      size_t end = text.find('\n', at);
      if (end == std::string::npos) end = text.size();
      std::string line = text.substr(at, end - at);
      if (!line.empty() && line.back() == '\r') line.pop_back();
      lines_.push_back(std::move(line));
      at = end + 1;
    }
  }

  std::string Get(std::string_view section, std::string_view key, std::string_view fallback = {}) const {
    const int line = Find(section, key);
    if (line < 0) return std::string(fallback);
    return text::Trim(std::string_view(lines_[line]).substr(lines_[line].find('=') + 1));
  }

  void Set(std::string_view section, std::string_view key, std::string_view value) {
    std::string line = std::string(key) + "=";
    for (char c : value) if (c != '\r' && c != '\n') line += c;
    if (const int at = Find(section, key); at >= 0) { lines_[at] = line; return; }
    int end = -1;
    std::string current;
    for (int i = 0; i < (int)lines_.size(); ++i) {
      if (IsSection(lines_[i])) current = Name(lines_[i]);
      if (Same(current, section) && !text::Trim(lines_[i]).empty()) end = i;
    }
    if (end < 0) { lines_.push_back("[" + std::string(section) + "]"); end = (int)lines_.size() - 1; }
    lines_.insert(lines_.begin() + end + 1, line);
  }

  std::string Text() const {
    std::string out;
    for (const std::string& line : lines_) out += line + "\r\n";
    return out;
  }

private:
  static bool Same(std::string_view a, std::string_view b) { return a.size() == b.size() && _strnicmp(a.data(), b.data(), a.size()) == 0; }
  static bool IsSection(const std::string& line) { const std::string t = text::Trim(line); return t.size() > 1 && t.front() == '[' && t.back() == ']'; }
  static std::string Name(const std::string& line) { const std::string t = text::Trim(line); return t.substr(1, t.size() - 2); }
  int Find(std::string_view section, std::string_view key) const {
    std::string current;
    for (int i = 0; i < (int)lines_.size(); ++i) {
      if (IsSection(lines_[i])) { current = Name(lines_[i]); continue; }
      const size_t equals = lines_[i].find('=');
      if (equals != std::string::npos && Same(current, section) && Same(text::Trim(std::string_view(lines_[i]).substr(0, equals)), key)) return i;
    }
    return -1;
  }
  std::vector<std::string> lines_;
};

std::wstring Path() {
  const std::wstring folder = files::Roaming();
  return folder.empty() ? folder : folder + L"\\settings.ini";
}

} // namespace

Settings LoadSettings() {
  Settings s;
  const auto data = files::Read(Path());
  if (!data) return s;
  const Ini ini(*data);
  const std::string volume = ini.Get("player", "volume");
  if (float v = 0; std::from_chars(volume.data(), volume.data() + volume.size(), v).ec == std::errc() && std::isfinite(v)) s.volume = std::clamp(v, 0.0f, 1.0f);
  s.autoplay = ini.Get("player", "autoplay", "1") != "0";
  s.libraryServer = ini.Get("library", "server");
  s.libraryAwayServer = ini.Get("library", "away");
  s.accent = ini.Get("appearance", "accent", "white");
  s.email = ini.Get("account", "user");
  s.autoUpdate = ini.Get("update", "automatic", "1") != "0";
  Settings::Place place;
  if (sscanf_s(ini.Get("window", "place").c_str(), "%d,%d,%d,%d", &place.x, &place.y, &place.width, &place.height) == 4 && place.width > 0 && place.height > 0) {
    place.maximized = ini.Get("window", "maximized") == "1";
    s.window = place;
  }
  return s;
}

void SaveSettings(const Settings& s) {
  const std::wstring path = Path();
  if (path.empty()) return;
  const std::string before = files::Read(path).value_or("");
  Ini ini(before);
  char volume[32];
  snprintf(volume, sizeof volume, "%.6f", std::isfinite(s.volume) ? std::clamp(s.volume, 0.0f, 1.0f) : 0.8f);
  ini.Set("player", "volume", volume);
  ini.Set("player", "autoplay", s.autoplay ? "1" : "0");
  ini.Set("library", "server", s.libraryServer);
  ini.Set("library", "away", s.libraryAwayServer);
  ini.Set("appearance", "accent", s.accent);
  ini.Set("account", "user", s.email);
  ini.Set("update", "automatic", s.autoUpdate ? "1" : "0");
  if (s.window) {
    char place[64];
    snprintf(place, sizeof place, "%d,%d,%d,%d", s.window->x, s.window->y, s.window->width, s.window->height);
    ini.Set("window", "place", place);
    ini.Set("window", "maximized", s.window->maximized ? "1" : "0");
  }
  if (const std::string after = ini.Text(); after != before) files::Write(path, after);
}

} // namespace som
