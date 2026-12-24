#include "library.h"
#include <windows.h>
#include <algorithm>
#include "files.h"
#include "json.h"

namespace som {
namespace { constexpr size_t kMaxRecent = 40; }

MusicLibrary::MusicLibrary(std::wstring path) : path_(std::move(path)) {
  if (path_.empty()) {
    if (const std::wstring folder = files::Roaming(); !folder.empty()) path_ = folder + L"\\library.json";
  }
  Load();
}

void MusicLibrary::Load() {
  const auto data = files::Read(path_);
  if (!data) return;
  bool ok = false;
  const json::Value root = json::Value::Parse(*data, &ok);
  if (!ok || !root.IsObject()) {
    // Unreadable. The next like would write over it, so set it aside first.
    CopyFileW(path_.c_str(), (path_ + L".unreadable").c_str(), FALSE);
    return;
  }
  liked_ = ParseSongs(root["liked"]);
  recent_ = ParseSongs(root["recent"]);
  // Version 1 kept no album history: start it from the songs.
  std::vector<Song> albums = ParseSongs(root["recentAlbums"]);
  if (albums.empty()) albums = recent_;
  for (auto it = albums.rbegin(); it != albums.rend(); ++it) RememberAlbum(*it);
  Relike();
}

void MusicLibrary::Changed() {
  ++revision_;
  Save();
}

void MusicLibrary::Save() const {
  json::Value root = json::Value::Object();
  root.Set("version", 2).Set("liked", SongsValue(liked_)).Set("recent", SongsValue(recent_)).Set("recentAlbums", SongsValue(recentAlbums_));
  files::Write(path_, json::Write(root, {true, true}));
}

void MusicLibrary::Relike() {
  likedIds_.clear();
  for (const Song& s : liked_) likedIds_.insert(s.id);
}

std::vector<Album> MusicLibrary::RecentAlbums() const {
  std::vector<Album> out;
  for (const Song& s : recentAlbums_) {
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

bool MusicLibrary::IsRecent(int64_t id) const {
  return std::any_of(recent_.begin(), recent_.end(), [id](const Song& s) { return s.id == id; });
}

bool MusicLibrary::IsRecentAlbum(int64_t id) const {
  return std::any_of(recentAlbums_.begin(), recentAlbums_.end(), [id](const Song& s) { return s.albumId == id; });
}

void MusicLibrary::ToggleLike(const Song& song) {
  const Song copy = song; // it may be one of ours, about to move
  const auto it = std::find_if(liked_.begin(), liked_.end(), [&](const Song& s) { return s.id == copy.id; });
  if (it != liked_.end()) liked_.erase(it);
  else liked_.insert(liked_.begin(), copy);
  Relike();
  Changed();
}

void MusicLibrary::AddRecent(const Song& song) {
  const Song copy = song;
  RememberAlbum(copy);
  std::erase_if(recent_, [&](const Song& s) { return s.id == copy.id; });
  recent_.insert(recent_.begin(), copy);
  if (recent_.size() > kMaxRecent) recent_.resize(kMaxRecent);
  Changed();
}

void MusicLibrary::RemoveRecent(int64_t id) {
  std::erase_if(recent_, [id](const Song& s) { return s.id == id; });
  Changed();
}

void MusicLibrary::RemoveRecentAlbum(int64_t id) {
  std::erase_if(recentAlbums_, [id](const Song& s) { return s.albumId == id; });
  Changed();
}

void MusicLibrary::ClearRecent() {
  recent_.clear();
  recentAlbums_.clear();
  Changed();
}

void MusicLibrary::RememberAlbum(const Song& song) {
  if (!song.albumId || song.album.empty()) return;
  std::erase_if(recentAlbums_, [&](const Song& s) { return s.albumId == song.albumId; });
  recentAlbums_.insert(recentAlbums_.begin(), song);
  if (recentAlbums_.size() > kMaxRecent) recentAlbums_.resize(kMaxRecent);
}

} // namespace som
