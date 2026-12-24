#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace som {

namespace json { class Value; }

// A song: from Apple's catalog, or the listener's music server (whose IDs are negative). The JSON
// field names are iTunes', so library.json and playlists read the same on Windows, Mac and iPhone.
struct Song {
  int64_t id = 0; // iTunes trackId
  std::string title, artist, album;
  int64_t artistId = 0, albumId = 0;
  int trackNumber = 0, discNumber = 1, discCount = 1;
  int durationMs = 0;
  std::string artwork; // artworkUrl100, or a cover on the server (see server_music.h)
  std::string genre, releaseDate, viewUrl;
  bool explicit_ = false;

  double Duration() const { return durationMs / 1000.0; }
  bool operator==(const Song&) const = default;
};

struct Album {
  int64_t id = 0; // iTunes collectionId
  std::string title, artist;
  int64_t artistId = 0;
  std::string artwork, genre, releaseDate, copyright, viewUrl;
  int trackCount = 0;
  bool explicit_ = false;
  bool operator==(const Album&) const = default;
};

struct ArtistRef {
  int64_t id = 0;
  std::string name, genre;
  bool operator==(const ArtistRef&) const = default;
};

enum class Load { Idle, Loading, Ready, Failed };

// False for anything that isn't a whole song, album or artist: music videos, podcasts, no ID or name.
bool ParseSong(const json::Value& v, Song& out);
bool ParseAlbum(const json::Value& v, Album& out);
bool ParseArtist(const json::Value& v, ArtistRef& out);
json::Value SongValue(const Song& song); // ParseSong reads it back
// Those that are songs; the rest fall out one by one.
std::vector<Song> ParseSongs(const json::Value& list);
json::Value SongsValue(const std::vector<Song>& songs);

} // namespace som
