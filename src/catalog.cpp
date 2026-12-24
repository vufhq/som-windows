#include "catalog.h"
#include <windows.h>
#include <algorithm>
#include <unordered_set>
#include "json.h"
#include "text.h"
#include "util.h"

namespace som {
namespace {

const std::string kItunes = "https://itunes.apple.com";
const std::string kCharts = "https://rss.marketingtools.apple.com/api/v2/";

// iTunes often lists an album twice, explicit and clean. Keeps the first of each.
std::vector<Album> DropDuplicateEditions(std::vector<Album> albums) {
  std::unordered_set<std::string> seen;
  std::erase_if(albums, [&](const Album& a) { return !seen.insert(text::Lower(a.title) + "|" + std::to_string(a.artistId)).second; });
  return albums;
}

// Explicit editions win, duplicates drop, newest first.
std::vector<Album> Tidy(std::vector<Album> albums) {
  std::stable_partition(albums.begin(), albums.end(), [](const Album& a) { return a.explicit_; });
  albums = DropDuplicateEditions(std::move(albums));
  std::stable_sort(albums.begin(), albums.end(), [](const Album& a, const Album& b) { return a.releaseDate > b.releaseDate; });
  return albums;
}

std::vector<Album> ParseAlbums(const json::Value& list) {
  std::vector<Album> out;
  for (const json::Value& item : list.Items())
    if (Album a; item["wrapperType"].Str() != "artist" && ParseAlbum(item, a)) out.push_back(std::move(a));
  return out;
}

std::string Join(const std::vector<int64_t>& ids) {
  std::string out;
  for (int64_t id : ids) out += (out.empty() ? "" : ",") + std::to_string(id);
  return out;
}

template <class Map, class Key> const typename Map::mapped_type& Page(const Map& pages, Key id) {
  static const typename Map::mapped_type none;
  const auto it = pages.find(id);
  return it == pages.end() ? none : it->second;
}

} // namespace

Catalog::Catalog(Fetch fetch, std::string region) : fetch_(std::move(fetch)) {
  if (!fetch_) fetch_ = [](std::string url, CancelToken cancel) { return net::Fetch(net::Client::General, {std::move(url)}, cancel); };
  if (region.empty()) {
    wchar_t name[16] = {};
    if (GetUserDefaultGeoName(name, (int)std::size(name))) region = Narrow(name);
  }
  if (region.empty()) return;
  if (region.size() == 2) country_ = text::Lower(region);
  countryName_ = text::RegionName(region);
  if (countryName_.starts_with("United ")) countryName_ = "the " + countryName_;
}

Task<std::optional<json::Value>> Catalog::Json(std::string url, CancelToken cancel) {
  const net::Response r = co_await fetch_(std::move(url), cancel);
  if (r.status != 200) co_return std::nullopt;
  bool ok = false;
  json::Value root = json::Value::Parse(r.body, &ok);
  if (!ok || !root.IsObject()) co_return std::nullopt;
  co_return std::move(root);
}

Task<std::optional<std::vector<Song>>> Catalog::LookUp(std::vector<int64_t> ids) {
  const auto found = co_await Json(kItunes + "/lookup?id=" + Join(ids) + Store());
  if (!found) co_return std::nullopt;
  std::unordered_map<int64_t, Song> byId;
  for (Song& s : ParseSongs((*found)["results"])) byId.try_emplace(s.id, std::move(s));
  std::vector<Song> out;
  for (int64_t id : ids)
    if (const auto it = byId.find(id); it != byId.end()) out.push_back(it->second);
  co_return std::move(out);
}

// --- Search ---------------------------------------------------------------------------------------

void Catalog::PerformSearch(const std::string& raw) {
  const std::string query = text::Trim(raw);
  if (query == search_.query && search_.state != Load::Failed) return;
  searchCancel_.Cancel();
  search_ = {query};
  const int generation = ++searchGeneration_;
  if (text::Length(query) < 2) return;
  search_.state = Load::Loading;
  searchCancel_ = CancelToken::Make();
  RunSearch(query, generation, searchCancel_);
}

Task<void> Catalog::RunSearch(std::string query, int generation, CancelToken cancel) {
  // Three requests; the page is ready when all have answered and at least one succeeded.
  const std::string term = "&term=" + net::UrlEncode(query) + Store();
  const auto songs = Json(kItunes + "/search?media=music&entity=song&limit=25" + term, cancel);
  const auto albums = Json(kItunes + "/search?media=music&entity=album&limit=24" + term, cancel);
  const auto artists = Json(kItunes + "/search?media=music&entity=musicArtist&limit=8" + term, cancel);
  const auto songResult = co_await songs;
  const auto albumResult = co_await albums;
  const auto artistResult = co_await artists;
  if (cancel.Cancelled() || generation != searchGeneration_) co_return;
  if (songResult) search_.songs = ParseSongs((*songResult)["results"]);
  // Relevance order stays; only the duplicate editions drop.
  if (albumResult) search_.albums = DropDuplicateEditions(ParseAlbums((*albumResult)["results"]));
  if (artistResult)
    for (const json::Value& item : (*artistResult)["results"].Items())
      if (ArtistRef a; ParseArtist(item, a)) search_.artists.push_back(std::move(a));
  search_.state = songResult || albumResult || artistResult ? Load::Ready : Load::Failed;
}

void Catalog::RetrySearch() {
  const std::string query = search_.query;
  search_.query.clear();
  PerformSearch(query);
}

// --- Albums and artists ---------------------------------------------------------------------------

const AlbumPage& Catalog::AlbumFor(int64_t id) const { return Page(albums_, id); }

void Catalog::LoadAlbumIfNeeded(int64_t id) {
  if (albums_.contains(id)) return;
  albums_[id].state = Load::Loading;
  LoadAlbum(id);
}

void Catalog::RetryAlbum(int64_t id) {
  albums_.erase(id);
  LoadAlbumIfNeeded(id);
}

Task<void> Catalog::LoadAlbum(int64_t id) {
  const auto root = co_await Json(kItunes + "/lookup?entity=song&limit=200&id=" + std::to_string(id) + Store());
  if (!root) { albums_[id].state = Load::Failed; co_return; }
  AlbumPage page;
  for (const json::Value& item : (*root)["results"].Items()) {
    if (item["wrapperType"].Str() == "collection") {
      if (Album a; !page.album.id && ParseAlbum(item, a)) page.album = std::move(a);
    } else if (Song s; ParseSong(item, s)) page.songs.push_back(std::move(s));
  }
  std::stable_sort(page.songs.begin(), page.songs.end(), [](const Song& a, const Song& b) {
    return a.discNumber != b.discNumber ? a.discNumber < b.discNumber : a.trackNumber < b.trackNumber;
  });
  page.state = page.album.id ? Load::Ready : Load::Failed;
  albums_[id] = std::move(page);
}

const ArtistPage& Catalog::ArtistFor(int64_t id) const { return Page(artists_, id); }

void Catalog::LoadArtistIfNeeded(int64_t id) {
  if (artists_.contains(id)) return;
  ArtistPage& page = artists_[id];
  page.state = Load::Loading;
  page.artist.id = id;
  LoadArtist(id);
}

void Catalog::RetryArtist(int64_t id) {
  artists_.erase(id);
  LoadArtistIfNeeded(id);
}

Task<void> Catalog::LoadArtist(int64_t id) {
  const auto albums = Json(kItunes + "/lookup?entity=album&limit=100&id=" + std::to_string(id) + Store());
  const auto songs = Json(kItunes + "/lookup?entity=song&limit=10&id=" + std::to_string(id) + Store());
  const auto albumResult = co_await albums;
  const auto songResult = co_await songs;
  ArtistPage page;
  page.artist.id = id;
  if (albumResult) {
    const json::Value& results = (*albumResult)["results"];
    for (const json::Value& item : results.Items()) {
      if (item["wrapperType"].Str() != "artist") continue;
      page.artist.name = item["artistName"].Str();
      page.artist.genre = item["primaryGenreName"].Str();
      page.viewUrl = item["artistLinkUrl"].Str();
      break;
    }
    page.albums = Tidy(ParseAlbums(results));
  }
  if (songResult) page.songs = ParseSongs((*songResult)["results"]);
  page.state = albumResult && !page.artist.name.empty() ? Load::Ready : Load::Failed;
  artists_[id] = std::move(page);
}

// --- Charts ---------------------------------------------------------------------------------------

void Catalog::LoadTopIfNeeded() {
  if (top_.songsState == Load::Idle) { top_.songsState = Load::Loading; LoadTopSongs(); }
  if (top_.albumsState == Load::Idle) { top_.albumsState = Load::Loading; LoadTopAlbums(); }
}

void Catalog::RetryTop() {
  if (top_.songsState == Load::Failed) top_.songsState = Load::Idle;
  if (top_.albumsState == Load::Failed) top_.albumsState = Load::Idle;
  LoadTopIfNeeded();
}

Task<void> Catalog::LoadTopSongs() {
  const auto feed = co_await Json(kCharts + country_ + "/music/most-played/25/songs.json");
  std::vector<int64_t> ids;
  if (feed)
    for (const json::Value& item : (*feed)["feed"]["results"].Items())
      if (const int64_t id = item["id"].Int()) ids.push_back(id);
  // The chart has names only; a lookup brings album, length and track details.
  std::optional<std::vector<Song>> songs;
  if (!ids.empty()) songs = co_await LookUp(std::move(ids));
  if (songs) top_.songs = std::move(*songs);
  top_.songsState = songs && !top_.songs.empty() ? Load::Ready : Load::Failed;
}

Task<void> Catalog::LoadTopAlbums() {
  const auto feed = co_await Json(kCharts + country_ + "/music/most-played/20/albums.json");
  if (!feed) { top_.albumsState = Load::Failed; co_return; }
  std::vector<Album> albums;
  for (const json::Value& item : (*feed)["feed"]["results"].Items()) {
    Album a;
    a.id = item["id"].Int();
    a.title = item["name"].Str();
    a.artist = item["artistName"].Str();
    a.artistId = item["artistId"].Int();
    a.artwork = item["artworkUrl100"].Str();
    a.releaseDate = item["releaseDate"].Str();
    a.viewUrl = item["url"].Str();
    if (const auto& genres = item["genres"].Items(); !genres.empty()) a.genre = genres.front()["name"].Str();
    a.explicit_ = item["contentAdvisoryRating"].Str().starts_with("Expl");
    if (a.id && !a.title.empty()) albums.push_back(std::move(a));
  }
  top_.albums = std::move(albums);
  top_.albumsState = top_.albums.empty() ? Load::Failed : Load::Ready;
}

// --- Genres and artists' top songs ----------------------------------------------------------------

const GenrePage& Catalog::GenreFor(int id) const { return Page(genres_, id); }

void Catalog::LoadGenreIfNeeded(int id) {
  if (GenreFor(id).state != Load::Idle) return;
  genres_[id] = {{}, Load::Loading};
  GenreChart(id);
}

void Catalog::RetryGenre(int id) {
  if (GenreFor(id).state == Load::Failed) genres_[id].state = Load::Idle;
  LoadGenreIfNeeded(id);
}

Task<std::optional<std::vector<Song>>> Catalog::GenreChart(int id) {
  if (GenreFor(id).state == Load::Ready) co_return GenreFor(id).songs;
  if (GenreFor(id).state != Load::Loading) genres_[id] = {{}, Load::Loading};
  // An older feed: its entries are a list, or a lone object when there is only one.
  const auto feed = co_await Json(kItunes + "/" + country_ + "/rss/topsongs/limit=50/genre=" + std::to_string(id) + "/json");
  std::vector<int64_t> ids;
  if (feed) {
    const json::Value& entry = (*feed)["feed"]["entry"];
    const auto add = [&](const json::Value& e) { if (const int64_t song = e["id"]["attributes"]["im:id"].Int()) ids.push_back(song); };
    if (entry.IsArray()) for (const json::Value& e : entry.Items()) add(e);
    else add(entry);
  }
  std::optional<std::vector<Song>> songs;
  if (!ids.empty()) songs = co_await LookUp(std::move(ids));
  if (!songs || songs->empty()) { genres_[id] = {{}, Load::Failed}; co_return std::nullopt; }
  genres_[id] = {*songs, Load::Ready};
  co_return std::move(songs);
}

Task<std::optional<Catalog::SongsByArtist>> Catalog::TopSongs(std::vector<int64_t> artists, int perArtist) {
  if (artists.empty()) co_return SongsByArtist{};
  const auto found = co_await Json(kItunes + "/lookup?id=" + Join(artists) + "&entity=song&limit=" + std::to_string(perArtist) + "&sort=popular" + Store());
  if (!found) co_return std::nullopt;
  SongsByArtist out;
  for (Song& s : ParseSongs((*found)["results"])) out[s.artistId].push_back(std::move(s));
  co_return std::move(out);
}

} // namespace som
