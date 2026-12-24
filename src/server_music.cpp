#include "server_music.h"

namespace som {
namespace server_id {
namespace {

// 64-bit FNV-1a of "kind:id", with the sign bit set.
int64_t Make(std::string_view kind, std::string_view id) {
  uint64_t hash = 0xcbf29ce484222325ull;
  const auto add = [&](std::string_view s) { for (unsigned char c : s) hash = (hash ^ c) * 0x100000001b3ull; };
  add(kind);
  add(":");
  add(id);
  return (int64_t)(hash | (1ull << 63));
}

} // namespace
int64_t Song(std::string_view id) { return Make("song", id); }
int64_t Album(std::string_view id) { return Make("album", id); }
int64_t Artist(std::string_view id) { return Make("artist", id); }
} // namespace server_id

namespace server_cover {
std::string Artwork(const std::string& coverId) { return coverId.empty() ? "" : std::string(kPrefix) + coverId; }
std::string Id(const std::string& artwork) { return artwork.starts_with(kPrefix) ? artwork.substr(kPrefix.size()) : ""; }
}

double ServerAlbum::Duration() const {
  double total = 0;
  for (const Song& s : songs) total += s.Duration();
  return total;
}

Album ServerAlbum::AsAlbum() const {
  Album a;
  a.id = id;
  a.title = title;
  a.artist = artist;
  a.artistId = artistId;
  a.artwork = artwork;
  a.genre = genre;
  a.releaseDate = year ? std::to_string(*year) : "";
  a.trackCount = (int)songs.size();
  return a;
}

} // namespace som
