#pragma once
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include "async.h"
#include "lyrics.h"
#include "model.h"
#include "net.h"

namespace som {

struct SearchPage {
  std::string query;
  std::vector<Song> songs;
  std::vector<Album> albums;
  std::vector<ArtistRef> artists;
  Load state = Load::Idle;
};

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

struct Charts {
  std::vector<Song> songs;
  std::vector<Album> albums;
  Load songsState = Load::Idle, albumsState = Load::Idle;
};

struct GenrePage {
  std::vector<Song> songs;
  Load state = Load::Idle;
};

// Apple's catalog: the iTunes Search API and the Apple Music charts. Reading a page never starts
// work; the Load… calls do, once, and a page is then kept for the session.
class Catalog {
public:
  using Fetch = std::function<Task<net::Response>(std::string url, CancelToken cancel)>;
  // `region` is two letters, such as "DE"; the PC's own when empty.
  explicit Catalog(Fetch fetch = {}, std::string region = {});
  Catalog(const Catalog&) = delete;

  const std::string& CountryName() const { return countryName_; } // "the United States"

  void PerformSearch(const std::string& query);
  void RetrySearch();
  const SearchPage& Search() const { return search_; }

  const AlbumPage& AlbumFor(int64_t id) const;
  void LoadAlbumIfNeeded(int64_t id);
  void RetryAlbum(int64_t id);

  const ArtistPage& ArtistFor(int64_t id) const;
  void LoadArtistIfNeeded(int64_t id);
  void RetryArtist(int64_t id);

  const Charts& Top() const { return top_; }
  void LoadTopIfNeeded();
  void RetryTop();

  const GenrePage& GenreFor(int id) const;
  void LoadGenreIfNeeded(int id);
  void RetryGenre(int id);
  // The genre's most-bought songs in chart order, so Explore and "For you" share one fetch.
  Task<std::optional<std::vector<Song>>> GenreChart(int id);

  using SongsByArtist = std::unordered_map<int64_t, std::vector<Song>>;
  // Each artist's most popular songs from one lookup, most popular first.
  Task<std::optional<SongsByArtist>> TopSongs(std::vector<int64_t> artists, int perArtist);

private:
  Task<std::optional<json::Value>> Json(std::string url, CancelToken cancel = {});
  // The songs with these IDs, in this order; those iTunes doesn't sell here are left out.
  Task<std::optional<std::vector<Song>>> LookUp(std::vector<int64_t> ids);
  Task<void> RunSearch(std::string query, int generation, CancelToken cancel);
  Task<void> LoadAlbum(int64_t id);
  Task<void> LoadArtist(int64_t id);
  Task<void> LoadTopSongs();
  Task<void> LoadTopAlbums();
  std::string Store() const { return "&country=" + country_; }

  Fetch fetch_;
  std::string country_ = "us", countryName_ = "the United States";
  SearchPage search_;
  int searchGeneration_ = 0;
  CancelToken searchCancel_;
  std::unordered_map<int64_t, AlbumPage> albums_;
  std::unordered_map<int64_t, ArtistPage> artists_;
  std::unordered_map<int, GenrePage> genres_;
  Charts top_;
};

} // namespace som
