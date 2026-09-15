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

} // namespace som::library
