#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace som {

namespace json { class Value; }

// Real catalog data from Apple's iTunes Search API and the Apple Music RSS charts.
struct Song {
  int64_t id = 0; // iTunes trackId
  std::string title, artist, album;
  int64_t artistId = 0, albumId = 0;
  int trackNumber = 0, discNumber = 1, discCount = 1;
  int durationMs = 0;
  std::string artwork; // artworkUrl100; artwork::Url gives other sizes
  std::string genre, releaseDate, viewUrl;
  bool explicit_ = false;
};

struct Album {
  int64_t id = 0; // iTunes collectionId
  std::string title, artist;
  int64_t artistId = 0;
  std::string artwork, genre, releaseDate, copyright, viewUrl;
  int trackCount = 0;
  bool explicit_ = false;
};

struct ArtistRef {
  int64_t id = 0;
  std::string name, genre;
};

enum class Load { Idle, Loading, Ready, Failed };

struct AlbumPage {
  Album album;
  std::vector<Song> songs;
  Load state = Load::Idle;
};

struct ArtistPage {
  ArtistRef artist;
  std::string viewUrl;
  std::vector<Album> albums;
  std::vector<Song> songs; // top songs
  Load state = Load::Idle;
};

struct LyricLine {
  double time = 0;
  std::string text;
};

struct LyricsPage {
  std::string text;
  std::vector<LyricLine> lines;
  bool instrumental = false;
  Load state = Load::Idle;
};

struct SearchPage {
  std::string query;
  std::vector<Song> songs;
  std::vector<Album> albums;
  std::vector<ArtistRef> artists;
  Load state = Load::Idle;
};

struct Charts {
  std::vector<Song> songs;
  std::vector<Album> albums;
  Load songsState = Load::Idle, albumsState = Load::Idle;
};

namespace catalog {

// Picks the storefront (country) from the Windows region.
void Init();
const std::string& CountryName();

void Search(const std::string& query);
void RetrySearch();
const SearchPage& GetSearch();

// Pages load on first request and are then kept for the session.
const AlbumPage& GetAlbum(int64_t id);
void RetryAlbum(int64_t id);
const ArtistPage& GetArtist(int64_t id);
void RetryArtist(int64_t id);
// Lyrics come from LRCLIB: the exact entry when its metadata agrees with iTunes', otherwise the best
// match of a search on the cleaned title and lead artist.
const LyricsPage& GetLyrics(const Song& song);
void RetryLyrics(int64_t id);
// "Deuces (Remix) [feat. Kanye West]" -> "Deuces"; "Song - Single" -> "Song".
std::string CleanTitle(const std::string& title);
// The lead artist of "A & B", "A, B" or "A feat. B".
std::string LeadArtist(const std::string& artist);
// The best of LRCLIB's search results for a song `seconds` long: synced beats plain, then the
// closest length. When nothing is close, only a lone result counts. -1 when none will do.
int PickLyrics(const json::Value& results, double seconds);
std::vector<LyricLine> ParseSyncedLyrics(const std::string& lrc);
int ActiveLyricLine(const std::vector<LyricLine>& lines, double seconds);
const Charts& GetTop();
void RetryTop();

bool ParseSong(const json::Value& v, Song& out);
std::string SongJson(const Song& song); // the iTunes field names, so ParseSong reads it back

} // namespace catalog
} // namespace som
