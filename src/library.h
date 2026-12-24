#pragma once
#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>
#include "model.h"

namespace som {

// The listener's own music: liked songs and recently played, with full details, in
// %APPDATA%\som\library.json. The same document the Mac and iPhone write.
class MusicLibrary {
public:
  explicit MusicLibrary(std::wstring path = {}); // empty: the listener's own
  const std::vector<Song>& Liked() const { return liked_; }
  const std::vector<Song>& Recent() const { return recent_; }
  // One song for each album played, newest first; kept apart from the song history's limit.
  const std::vector<Song>& RecentAlbumSongs() const { return recentAlbums_; }
  std::vector<Album> RecentAlbums() const;
  int Revision() const { return revision_; } // bumped by every change
  bool IsLiked(int64_t songId) const { return likedIds_.contains(songId); }
  bool IsRecent(int64_t songId) const;
  bool IsRecentAlbum(int64_t albumId) const;

  void ToggleLike(const Song& song);
  void AddRecent(const Song& song);
  // Forgetting what was played never touches liked songs.
  void RemoveRecent(int64_t songId);
  void RemoveRecentAlbum(int64_t albumId);
  void ClearRecent();

private:
  void Load();
  void Changed();
  void Save() const;
  void RememberAlbum(const Song& song);
  void Relike();
  std::wstring path_;
  int revision_ = 0;
  std::vector<Song> liked_, recent_, recentAlbums_;
  std::unordered_set<int64_t> likedIds_; // so every row can ask IsLiked without a search
};

} // namespace som
