#pragma once
#include <cstdint>
#include <vector>
#include "catalog.h"

// The listener's own music: liked songs and recently played, with full metadata, kept in
// %APPDATA%\som\library.json.
namespace som::library {

void Load();
const std::vector<Song>& Liked();
const std::vector<Song>& Recent();
std::vector<Album> RecentAlbums();
bool IsLiked(int64_t songId);
void ToggleLike(const Song& song);
void AddRecent(const Song& song);
bool IsRecent(int64_t songId);
bool IsRecentAlbum(int64_t albumId);
// Forgetting what was played never touches liked songs.
void RemoveRecent(int64_t songId);
void RemoveRecentAlbum(int64_t albumId);
void ClearRecent();

} // namespace som::library
