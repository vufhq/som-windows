#include "library.h"
#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <cstdio>
#include <string>
#include "json.h"

namespace som::library {
namespace {

constexpr size_t kMaxRecent = 40;
std::vector<Song> g_liked, g_recent;
// One representative song per album keeps album history independent of the song limit.
std::vector<Song> g_recentAlbums;

void RememberAlbum(const Song& song) {
  if (!song.albumId || song.album.empty()) return;
  g_recentAlbums.erase(std::remove_if(g_recentAlbums.begin(), g_recentAlbums.end(),
    [&](const Song& s) { return s.albumId == song.albumId; }), g_recentAlbums.end());
  g_recentAlbums.insert(g_recentAlbums.begin(), song);
  if (g_recentAlbums.size() > kMaxRecent) g_recentAlbums.resize(kMaxRecent);
}

std::wstring Path() {
  PWSTR appData = nullptr;
  std::wstring path;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appData))) {
    path = std::wstring(appData) + L"\\som";
    CreateDirectoryW(path.c_str(), nullptr);
    path += L"\\library.json";
  }
  CoTaskMemFree(appData);
  return path;
}

void ReadList(const json::Value& list, std::vector<Song>& out) {
  for (const json::Value& item : list.Items()) {
    Song s;
    if (catalog::ParseSong(item, s)) out.push_back(std::move(s));
  }
}

void AppendList(std::string& out, const std::vector<Song>& songs) {
  out += '[';
  for (size_t i = 0; i < songs.size(); ++i) {
    if (i) out += ",\n";
    out += catalog::SongJson(songs[i]);
  }
  out += ']';
}

void Save() {
  const std::wstring path = Path();
  if (path.empty()) return;
  std::string out = "{\"version\":2,\n\"liked\":";
  AppendList(out, g_liked);
  out += ",\n\"recent\":";
  AppendList(out, g_recent);
  out += ",\n\"recentAlbums\":";
  AppendList(out, g_recentAlbums);
  out += "}\n";
  // Write a temporary file and swap it in, so a crash never leaves half a library.
  const std::wstring temp = path + L".tmp";
  FILE* f = nullptr;
  _wfopen_s(&f, temp.c_str(), L"wb");
  if (!f) return;
  const bool written = fwrite(out.data(), 1, out.size(), f) == out.size();
  fclose(f);
  if (written) MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}

} // namespace

void Load() {
  const std::wstring path = Path();
  FILE* f = nullptr;
  if (!path.empty()) _wfopen_s(&f, path.c_str(), L"rb");
  if (!f) return;
  std::string text;
  char buf[65536];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, n);
  fclose(f);
  bool ok = false;
  const json::Value root = json::Value::Parse(text, &ok);
  if (!ok) return;
  g_liked.clear();
  g_recent.clear();
  g_recentAlbums.clear();
  ReadList(root["liked"], g_liked);
  ReadList(root["recent"], g_recent);
  std::vector<Song> albums;
  ReadList(root["recentAlbums"], albums);
  if (root["recentAlbums"].IsNull()) albums = g_recent; // migrate version 1 libraries
  for (auto it = albums.rbegin(); it != albums.rend(); ++it) RememberAlbum(*it);
}

const std::vector<Song>& Liked() { return g_liked; }
const std::vector<Song>& Recent() { return g_recent; }

std::vector<Album> RecentAlbums() {
  std::vector<Album> out;
  for (const Song& s : g_recentAlbums) {
    Album a;
    a.id = s.albumId;
    a.title = s.album;
    a.artist = s.artist;
    a.artistId = s.artistId;
    a.artwork = s.artwork;
    a.genre = s.genre;
    a.releaseDate = s.releaseDate;
    out.push_back(std::move(a));
  }
  return out;
}

bool IsLiked(int64_t id) {
  return std::any_of(g_liked.begin(), g_liked.end(), [id](const Song& s) { return s.id == id; });
}

void ToggleLike(const Song& song) {
  auto it = std::find_if(g_liked.begin(), g_liked.end(), [&](const Song& s) { return s.id == song.id; });
  if (it != g_liked.end()) g_liked.erase(it);
  else g_liked.insert(g_liked.begin(), song);
  Save();
}

void AddRecent(const Song& song) {
  RememberAlbum(song);
  g_recent.erase(std::remove_if(g_recent.begin(), g_recent.end(), [&](const Song& s) { return s.id == song.id; }), g_recent.end());
  g_recent.insert(g_recent.begin(), song);
  if (g_recent.size() > kMaxRecent) g_recent.resize(kMaxRecent);
  Save();
}

bool IsRecent(int64_t id) {
  return std::any_of(g_recent.begin(), g_recent.end(), [id](const Song& s) { return s.id == id; });
}

bool IsRecentAlbum(int64_t id) {
  return std::any_of(g_recentAlbums.begin(), g_recentAlbums.end(), [id](const Song& s) { return s.albumId == id; });
}

void RemoveRecent(int64_t id) {
  std::erase_if(g_recent, [id](const Song& s) { return s.id == id; });
  Save();
}

void RemoveRecentAlbum(int64_t id) {
  std::erase_if(g_recentAlbums, [id](const Song& s) { return s.albumId == id; });
  Save();
}

void ClearRecent() {
  g_recent.clear();
  g_recentAlbums.clear();
  Save();
}

} // namespace som::library
