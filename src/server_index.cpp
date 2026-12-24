#include "server_index.h"
#include <algorithm>
#include <climits>
#include <map>
#include <unordered_set>
#include "dates.h"
#include "files.h"
#include "format.h"
#include "json.h"
#include "lyrics.h"
#include "random.h"
#include "text.h"

namespace som {
namespace {

using Entry = MusicServer::Entry;

std::string Key(const std::string& title) { return text::Normalize(lyrics::CleanTitle(title)); }

struct Credit {
  std::optional<std::string> id;
  std::string name;
  bool isExact = false; // from one of OpenSubsonic's lists of artists, rather than a song's display artist
  std::string Key() const { return id ? "id:" + *id : "name:" + text::Normalize(name); }
};

// The song's artists: OpenSubsonic's list, or else the one artist the song names.
std::vector<Credit> SongArtists(const Entry& e) {
  std::vector<Credit> out;
  for (const auto& a : e.artists)
    if (std::string name = text::Trim(a.name.value_or("")); !name.empty()) out.push_back({a.id, std::move(name), true});
  if (!out.empty()) return out;
  std::string name = text::Trim(e.artist ? *e.artist : e.displayArtist.value_or(""));
  if (!name.empty()) out.push_back({e.artistId, std::move(name), false});
  return out;
}

// The album's artist: OpenSubsonic's album artist, or else the song's first artist.
Credit AlbumArtist(const Entry& e) {
  for (const auto& a : e.albumArtists)
    if (std::string name = text::Trim(a.name.value_or("")); !name.empty()) return {a.id, std::move(name), true};
  if (std::string display = text::Trim(e.displayAlbumArtist.value_or("")); !display.empty()) return {std::nullopt, std::move(display), false};
  auto artists = SongArtists(e);
  return artists.empty() ? Credit{std::nullopt, "Unknown artist", false} : std::move(artists[0]);
}

const std::optional<std::string>& Cover(const Entry& e) { return e.coverArt ? e.coverArt : e.albumId; }

// The song as the catalog shapes one, so rows, likes, playlists and the player take it.
Song AsSong(const Entry& e, int64_t albumId, int64_t artistId, int discCount) {
  Song s;
  s.id = server_id::Song(e.id);
  s.title = e.title;
  if (e.displayArtist) s.artist = *e.displayArtist;
  else if (e.artist) s.artist = *e.artist;
  else for (const Credit& c : SongArtists(e)) s.artist += (s.artist.empty() ? "" : ", ") + c.name;
  s.album = e.album.value_or("");
  s.artistId = artistId;
  s.albumId = albumId;
  s.trackNumber = std::max(0, e.track.value_or(0));
  s.discNumber = std::max(1, e.discNumber.value_or(1));
  s.discCount = discCount;
  s.durationMs = (int)std::min<int64_t>(std::max(0, e.duration.value_or(0)) * 1000ll, INT_MAX);
  s.artwork = server_cover::Artwork(Cover(e).value_or(""));
  s.genre = e.genre.value_or("");
  s.releaseDate = e.year ? std::to_string(*e.year) : "";
  return s;
}

template <class T, class Map> const T* At(const std::vector<T>& list, const Map& index, const typename Map::key_type& key) {
  const auto it = index.find(key);
  return it == index.end() ? nullptr : &list[it->second];
}

} // namespace

// --- The list, arranged ---------------------------------------------------------------------------

std::vector<std::string> ServerSongs::GenreNames(const std::string& tag) {
  std::vector<std::string> out;
  for (size_t at = 0; at <= tag.size();) {
    size_t end = tag.find_first_of(";,", at);
    if (end == std::string::npos) end = tag.size();
    if (std::string name = text::Trim(std::string_view(tag).substr(at, end - at)); !name.empty()) out.push_back(std::move(name));
    at = end + 1;
  }
  return out;
}

ServerSongs::ServerSongs(std::vector<Entry> entries) : entries_(std::move(entries)) {
  // Who's who. An artist the server gives an ID is known by it, and a name that comes without one joins
  // the artist with that name. Names from OpenSubsonic's lists of artists beat a song's "A feat. B".
  struct Who { std::vector<std::string> artists; std::string albumArtist; };
  std::unordered_map<std::string, Credit> names;
  std::vector<std::pair<std::vector<Credit>, Credit>> credited(entries_.size());
  for (size_t i = 0; i < entries_.size(); ++i) {
    credited[i] = {SongArtists(entries_[i]), AlbumArtist(entries_[i])};
    const auto note = [&](const Credit& c) {
      const auto [it, isNew] = names.try_emplace(c.Key(), c);
      if (!isNew && !it->second.isExact && c.isExact) it->second = c;
    };
    for (const Credit& c : credited[i].first) note(c);
    note(credited[i].second);
  }
  std::vector<std::string> ids;
  for (const auto& [key, credit] : names) if (key.starts_with("id:")) ids.push_back(key);
  std::sort(ids.begin(), ids.end());
  std::unordered_map<std::string, std::string> keyForName;
  for (const std::string& key : ids) keyForName.try_emplace(text::Normalize(names[key].name), key);
  const auto resolve = [&](const Credit& c) {
    if (c.id) return c.Key();
    const auto it = keyForName.find(text::Normalize(c.name));
    return it == keyForName.end() ? c.Key() : it->second;
  };
  std::vector<Who> who(entries_.size());
  for (size_t i = 0; i < entries_.size(); ++i) {
    for (const Credit& c : credited[i].first) who[i].artists.push_back(resolve(c));
    who[i].albumArtist = resolve(credited[i].second);
  }
  credited.clear();

  std::unordered_map<std::string, std::vector<size_t>> groups;
  std::vector<std::string> order;
  for (size_t i = 0; i < entries_.size(); ++i) {
    const Entry& e = entries_[i];
    byTitle_[Key(e.title)].push_back(&e);
    if (e.album && !e.album->empty()) byAlbum_[Key(*e.album)].push_back(&e);
    bySongId_[server_id::Song(e.id)] = &e;
    std::string group = e.albumId ? "id:" + *e.albumId : "name:" + text::Normalize(e.album.value_or("")) + "|" + who[i].albumArtist;
    auto& list = groups[group];
    if (list.empty()) order.push_back(std::move(group));
    list.push_back(i);
  }

  struct Tagged { std::string name; std::vector<int64_t> albums; int songs = 0; }; // spelled as first seen
  struct Credited { std::vector<int64_t> albums, appearsOn; int songs = 0; };
  std::unordered_map<std::string, Tagged> tagged;
  std::unordered_map<std::string, Credited> credits;
  const auto nameOf = [&](const std::string& key) { const auto it = names.find(key); return it == names.end() ? "Unknown artist" : it->second.name; };
  for (const std::string& group : order) {
    std::vector<size_t>& list = groups[group];
    std::stable_sort(list.begin(), list.end(), [&](size_t a, size_t b) {
      const auto rank = [&](size_t i) { return std::pair(entries_[i].discNumber.value_or(1), entries_[i].track.value_or(0)); };
      return rank(a) < rank(b);
    });
    const Entry& first = entries_[list[0]];
    const std::string albumArtist = who[list[0]].albumArtist;
    ServerAlbum album;
    album.id = server_id::Album(group);
    int discCount = 1;
    for (size_t i : list) discCount = std::max(discCount, entries_[i].discNumber.value_or(1));
    std::unordered_set<std::string> others;
    std::vector<std::pair<std::string, Tagged>> genres; // this album's, in the order seen
    for (size_t i : list) {
      const Entry& e = entries_[i];
      const auto& artists = who[i].artists;
      album.songs.push_back(AsSong(e, album.id, server_id::Artist(artists.empty() ? albumArtist : artists[0]), discCount));
      for (const std::string& artist : std::set<std::string>(artists.begin(), artists.end())) {
        if (artist == albumArtist) continue;
        ++credits[artist].songs;
        if (others.insert(artist).second) credits[artist].appearsOn.push_back(album.id);
      }
      for (const std::string& name : GenreNames(e.genre.value_or(""))) {
        const std::string key = text::Normalize(name);
        auto it = std::find_if(genres.begin(), genres.end(), [&](const auto& g) { return g.first == key; });
        if (it == genres.end()) it = genres.insert(genres.end(), {key, {name}});
        ++it->second.songs;
      }
      if (e.year && *e.year > 0) album.year = std::max(album.year.value_or(0), *e.year);
      if (album.genre.empty()) album.genre = e.genre.value_or("");
    }
    credits[albumArtist].albums.push_back(album.id);
    credits[albumArtist].songs += (int)list.size();
    for (const auto& [key, genre] : genres) {
      if (key.empty()) continue;
      Tagged& t = tagged.try_emplace(key, Tagged{genre.name}).first->second;
      t.albums.push_back(album.id);
      t.songs += genre.songs;
    }
    album.title = text::Trim(first.album.value_or(""));
    if (album.title.empty()) album.title = "Unknown album";
    album.artist = nameOf(albumArtist);
    album.artistId = server_id::Artist(albumArtist);
    album.artwork = server_cover::Artwork(Cover(first).value_or(""));
    albums_.push_back(std::move(album));
  }

  // A to Z the way Finder sorts names, so "Track 2" comes before "Track 10".
  std::sort(albums_.begin(), albums_.end(), [](const ServerAlbum& a, const ServerAlbum& b) {
    if (const int c = text::CompareNaturally(a.title, b.title)) return c < 0;
    if (const int c = text::CompareNaturally(a.artist, b.artist)) return c < 0;
    return a.id < b.id;
  });
  for (int i = 0; i < (int)albums_.size(); ++i) {
    albumAt_[albums_[i].id] = i;
    for (const Song& s : albums_[i].songs) albumOfSong_[s.id] = albums_[i].id;
  }

  for (auto& [key, c] : credits) artists_.push_back({server_id::Artist(key), nameOf(key), std::move(c.albums), std::move(c.appearsOn), c.songs});
  std::sort(artists_.begin(), artists_.end(), [](const ServerArtist& a, const ServerArtist& b) {
    if (const int c = text::CompareNaturally(a.name, b.name)) return c < 0;
    return a.id < b.id;
  });
  for (int i = 0; i < (int)artists_.size(); ++i) {
    artistAt_[artists_[i].id] = i;
    artistNamed_.try_emplace(text::Normalize(artists_[i].name), i);
  }

  // Newest first, then in the order of the albums, which is A to Z already.
  const auto newestFirst = [&](std::vector<int64_t>& list) {
    std::sort(list.begin(), list.end(), [&](int64_t a, int64_t b) {
      const int x = albumAt_[a], y = albumAt_[b], xYear = albums_[x].year.value_or(0), yYear = albums_[y].year.value_or(0);
      if (xYear != yYear) return xYear > yYear;
      const int c = text::CompareNaturally(albums_[x].title, albums_[y].title);
      return c ? c < 0 : a < b;
    });
  };
  for (auto& [key, t] : tagged) {
    newestFirst(t.albums);
    genres_.push_back({key, std::move(t.name), std::move(t.albums), t.songs});
  }
  std::sort(genres_.begin(), genres_.end(), [](const ServerGenre& a, const ServerGenre& b) {
    if (a.albums.size() != b.albums.size()) return a.albums.size() > b.albums.size();
    const int c = text::CompareNaturally(a.name, b.name);
    return c ? c < 0 : a.id < b.id;
  });
  for (int i = 0; i < (int)genres_.size(); ++i) genreAt_[genres_[i].id] = i;

  std::map<int, std::vector<int64_t>, std::greater<>> byDecade;
  for (const ServerAlbum& a : albums_) // before 1900 is a wrong tag, not a release year
    if (a.year && *a.year >= 1900) byDecade[*a.year / 10 * 10].push_back(a.id);
  for (auto& [decade, list] : byDecade) {
    newestFirst(list);
    decades_.push_back({decade, std::move(list)});
  }
}

const Entry* ServerSongs::EntryFor(const Song& song) const {
  if (server_id::IsServer(song.id))
    if (const auto it = bySongId_.find(song.id); it != bySongId_.end()) return it->second;
  const auto it = byTitle_.find(Key(song.title));
  return it == byTitle_.end() ? nullptr : MusicServer::Pick(it->second, song);
}

std::optional<int64_t> ServerSongs::AlbumIdOf(const Song& song) const {
  if (server_id::IsServer(song.albumId) && albumAt_.contains(song.albumId)) return song.albumId;
  const Entry* entry = EntryFor(song);
  if (!entry) return std::nullopt;
  const auto it = albumOfSong_.find(server_id::Song(entry->id));
  return it == albumOfSong_.end() ? std::nullopt : std::optional(it->second);
}

const ServerAlbum* ServerSongs::AlbumWith(int64_t id) const { return At(albums_, albumAt_, id); }
const ServerArtist* ServerSongs::ArtistWith(int64_t id) const { return At(artists_, artistAt_, id); }
const ServerArtist* ServerSongs::ArtistNamed(const std::string& name) const { return At(artists_, artistNamed_, text::Normalize(name)); }
const ServerGenre* ServerSongs::GenreWith(const std::string& id) const { return At(genres_, genreAt_, id); }

bool ServerSongs::HasSongsFrom(const Album& album) const {
  if (server_id::IsServer(album.id) && albumAt_.contains(album.id)) return true;
  const std::string title = Key(album.title), lead = text::Normalize(lyrics::LeadArtist(album.artist));
  if (title.empty() || lead.empty()) return false;
  const bool isCompilation = lead == "various artists" || lead == "various";
  const auto byLead = [&](const Entry* e) {
    for (const auto& names : {e->ArtistNames(), e->AlbumArtistNames()})
      for (const std::string& n : names) if (text::ContainsWords(text::Normalize(n), lead)) return true;
    return false;
  };
  if (const auto it = byAlbum_.find(title); it != byAlbum_.end() && (isCompilation || std::any_of(it->second.begin(), it->second.end(), byLead))) return true;
  if (format::AlbumTitle(album.title).kind != "Single") return false;
  const auto it = byTitle_.find(title);
  return it != byTitle_.end() && std::any_of(it->second.begin(), it->second.end(), byLead);
}

// --- Asking ---------------------------------------------------------------------------------------

ServerIndex::ServerIndex(MusicServer& server, std::wstring path, std::function<double()> now)
    : server_(server), path_(std::move(path)), now_(now ? std::move(now) : dates::Now),
      state_(server.IsSetUp() ? State::Idle : State::NotSetUp), hasLoadedSaved_(path_.empty()) {}

std::wstring ServerIndex::DefaultPath() {
  const std::wstring folder = files::Local();
  return folder.empty() ? folder : folder + L"\\server-songs.json";
}

const ServerIndex::Availability& ServerIndex::AvailabilityOf(const Song& song) const {
  static const Availability missing{Availability::Kind::Missing}, unknown{};
  if (state_ == State::NotSetUp) return missing;
  if (!songs_) return unknown;
  if (const auto it = memo_.find(song.id); it != memo_.end()) return it->second;
  const Entry* entry = songs_->EntryFor(song);
  return memo_[song.id] = entry ? Availability{Availability::Kind::Available, entry->id} : missing;
}

bool ServerIndex::HasSongsFrom(const Album& album) const {
  if (state_ == State::NotSetUp) return false;
  if (!songs_) return true;
  if (album.id)
    if (const auto it = albumMemo_.find(album.id); it != albumMemo_.end()) return it->second;
  const bool found = songs_->HasSongsFrom(album);
  if (album.id) albumMemo_[album.id] = found;
  return found;
}

std::vector<Song> ServerIndex::OnServer(const std::vector<Song>& songs) const {
  std::vector<Song> out;
  for (const Song& s : songs) if (IsOnServer(s)) out.push_back(s);
  return out;
}

std::vector<Album> ServerIndex::OnServer(const std::vector<Album>& albums) const {
  std::vector<Album> out;
  for (const Album& a : albums) if (HasSongsFrom(a)) out.push_back(a);
  return out;
}

const std::vector<ServerAlbum>& ServerIndex::Albums() const { static const std::vector<ServerAlbum> none; return songs_ ? songs_->Albums() : none; }
const std::vector<ServerArtist>& ServerIndex::Artists() const { static const std::vector<ServerArtist> none; return songs_ ? songs_->Artists() : none; }
const std::vector<ServerGenre>& ServerIndex::Genres() const { static const std::vector<ServerGenre> none; return songs_ ? songs_->Genres() : none; }
const std::vector<ServerDecade>& ServerIndex::Decades() const { static const std::vector<ServerDecade> none; return songs_ ? songs_->Decades() : none; }

const ServerDecade* ServerIndex::DecadeOf(int year) const {
  for (const ServerDecade& d : Decades()) if (d.id == year) return &d;
  return nullptr;
}

ServerIndex::AlbumList ServerIndex::AlbumsWith(const std::vector<int64_t>& ids) const {
  AlbumList out;
  for (int64_t id : ids) if (const ServerAlbum* a = AlbumWith(id)) out.push_back(a);
  return out;
}

ServerIndex::ArtistAlbums ServerIndex::AlbumsOf(const ServerArtist& artist) const {
  const auto newestFirst = [&](const std::vector<int64_t>& ids) {
    AlbumList list = AlbumsWith(ids);
    std::stable_sort(list.begin(), list.end(), [](const ServerAlbum* a, const ServerAlbum* b) {
      const int x = a->year.value_or(0), y = b->year.value_or(0);
      return x != y ? x > y : a->title < b->title;
    });
    return list;
  };
  return {newestFirst(artist.albums), newestFirst(artist.appearsOn)};
}

// Each album's songs by the artist: all of their own albums, and only theirs on others'.
std::vector<std::vector<Song>> ServerIndex::SongLists(const ServerArtist& artist) const {
  const std::string wanted = text::Normalize(artist.name);
  const ArtistAlbums albums = AlbumsOf(artist);
  std::vector<std::vector<Song>> out;
  for (const ServerAlbum* a : albums.own) out.push_back(a->songs);
  for (const ServerAlbum* a : albums.appearsOn) {
    out.emplace_back();
    for (const Song& s : a->songs) if (text::ContainsWords(text::Normalize(s.artist), wanted)) out.back().push_back(s);
  }
  return out;
}

std::vector<Song> ServerIndex::SongsOf(const ServerArtist& artist) const {
  std::vector<Song> out;
  for (auto& list : SongLists(artist)) out.insert(out.end(), list.begin(), list.end());
  return out;
}

std::vector<Song> ServerIndex::SongsByArtistNamed(const std::string& name, int limit) const {
  const ServerArtist* artist = songs_ ? songs_->ArtistNamed(name) : nullptr;
  std::vector<Song> out;
  if (!artist) return out;
  const auto lists = SongLists(*artist);
  size_t longest = 0;
  for (const auto& list : lists) longest = std::max(longest, list.size());
  for (size_t turn = 0; turn < longest; ++turn)
    for (const auto& list : lists) {
      if ((int)out.size() >= limit) return out;
      if (turn < list.size()) out.push_back(list[turn]);
    }
  return out;
}

ServerIndex::AlbumList ServerIndex::AlbumsByArtistsNamed(const std::vector<std::string>& names, const std::vector<Song>& played, int limit) const {
  if (!songs_ || limit <= 0) return {};
  std::set<int64_t> skip, artists, taken;
  for (const Song& s : played) if (const auto id = songs_->AlbumIdOf(s)) skip.insert(*id);
  std::vector<AlbumList> lists;
  size_t longest = 0;
  for (const std::string& name : names) {
    const ServerArtist* artist = songs_->ArtistNamed(name);
    if (!artist) artist = songs_->ArtistNamed(lyrics::LeadArtist(name));
    if (!artist || !artists.insert(artist->id).second) continue;
    AlbumList own = AlbumsOf(*artist).own;
    std::erase_if(own, [&](const ServerAlbum* a) { return skip.contains(a->id); });
    longest = std::max(longest, own.size());
    lists.push_back(std::move(own));
  }
  AlbumList out;
  for (size_t depth = 0; depth < longest; ++depth)
    for (const AlbumList& list : lists) {
      if ((int)out.size() >= limit) return out;
      if (depth < list.size() && taken.insert(list[depth]->id).second) out.push_back(list[depth]);
    }
  return out;
}

ServerIndex::AlbumList ServerIndex::AlbumsToTry(const std::vector<Song>& played, const std::set<int64_t>& excluding, uint64_t seed, int limit) const {
  if (!songs_ || limit <= 0) return {};
  std::set<int64_t> skip = excluding;
  for (const Song& s : played) if (const auto id = songs_->AlbumIdOf(s)) skip.insert(*id);
  SeededRandom random(seed);
  const auto& albums = songs_->Albums();
  std::vector<size_t> order(albums.size());
  for (size_t i = 0; i < order.size(); ++i) order[i] = i;
  AlbumList out;
  for (size_t at = 0; at < order.size() && (int)out.size() < limit; ++at) {
    std::swap(order[at], order[at + random.Below(order.size() - at)]);
    if (const ServerAlbum& a = albums[order[at]]; !skip.contains(a.id)) out.push_back(&a);
  }
  return out;
}

uint64_t ServerIndex::DaySeed(double date, const _TIME_ZONE_INFORMATION* zone) {
  const dates::Local day = dates::ToLocal(date, zone);
  return (uint64_t)std::max(0, day.year * 10'000 + day.month * 100 + day.day);
}

Task<MusicServer::Resolution> ServerIndex::StreamFor(Song song) {
  const Availability found = AvailabilityOf(song);
  switch (found.kind) {
    case Availability::Kind::Available: return server_.Stream(found.id);
    case Availability::Kind::Missing: return Task<MusicServer::Resolution>::Of({});
    default: return server_.Resolve(std::move(song));
  }
}

// --- Keeping the list -----------------------------------------------------------------------------

struct ServerIndex::Saved {
  static constexpr int kVersion = 2; // keeps each song's album, artist, cover and track details
  double syncedAt = 0;
  std::optional<std::string> lastScan;
  std::shared_ptr<const ServerSongs> songs;
};

Task<void> ServerIndex::LoadSaved() {
  if (path_.empty() || !server_.IsSetUp() || songs_) { hasLoadedSaved_ = true; co_return; }
  auto saved = std::make_shared<std::optional<Saved>>();
  OnDisk([path = path_, saved] {
    const auto data = files::Read(path);
    if (!data) return;
    const json::Value root = json::Value::Parse(*data);
    if (root["version"].Int() != Saved::kVersion || !root["syncedAt"].IsNumber()) return;
    std::vector<Entry> entries;
    for (const json::Value& v : root["songs"].Items())
      if (auto e = Entry::Parse(v)) entries.push_back(std::move(*e));
    Saved s;
    s.syncedAt = root["syncedAt"].Num() + dates::kReference;
    if (root["lastScan"].IsString()) s.lastScan = root["lastScan"].Str();
    s.songs = std::make_shared<const ServerSongs>(std::move(entries));
    *saved = std::move(s);
  });
  const Task<void> read = disk_;
  co_await read;
  hasLoadedSaved_ = true;
  if (*saved && !songs_ && server_.IsSetUp()) Use((*saved)->songs, (*saved)->syncedAt, (*saved)->lastScan);
}

Task<void> ServerIndex::RefreshList(Refresh kind) {
  if (running_) return running_;
  if (!server_.IsSetUp()) { Forget(); return {}; }
  if (state_ == State::NotSetUp) state_ = State::Idle;
  if (kind == Refresh::Automatic && (!hasLoadedSaved_ || (syncedAt_ && now_() - *syncedAt_ < kRefreshInterval))) return {};
  const int id = ++fetch_;
  state_ = State::Syncing;
  running_ = async::Spawn([this, kind, id]() -> Task<void> {
    co_await Sync(kind, id);
    if (fetch_ == id) running_ = {};
  });
  return running_;
}

void ServerIndex::SettingsChanged() {
  running_ = {};
  ++fetch_;
  DeleteSaved();
  RefreshList(Refresh::Full);
}

Task<void> ServerIndex::Flush() {
  const Task<void> disk = disk_;
  if (disk) co_await disk;
}

Task<void> ServerIndex::Sync(Refresh kind, int id) {
  const auto configuration = server_.Config();
  const auto stillWanted = [&] { return id == fetch_ && server_.Config() == configuration; };
  const auto status = co_await server_.GetScanStatus();
  if (!stillWanted()) co_return;
  if (kind != Refresh::Full && songs_ && status && !status->scanning && status->lastScan && status->lastScan == lastScan_) {
    syncedAt_ = now_();
    state_ = State::Idle;
    co_return;
  }

  std::vector<Entry> entries;
  std::unordered_set<std::string> seen;
  for (int page = 0; page < kMaxPages; ++page) {
    auto listing = co_await server_.ListSongs(page * kPageSize, kPageSize);
    if (!stillWanted()) co_return;
    if (listing.kind != MusicServer::Listing::Kind::Songs) { state_ = State::Failed; co_return; }
    const size_t before = entries.size();
    for (Entry& e : listing.songs) if (seen.insert(e.id).second) entries.push_back(std::move(e));
    if (listing.songs.size() < kPageSize || entries.size() == before) break;
  }
  // A server that lists nothing for an empty search is asked song by song instead.
  if (entries.empty()) { state_ = State::Failed; co_return; }

  auto listed = std::make_shared<std::vector<Entry>>(std::move(entries));
  const auto built = co_await async::OnWorker([listed] { return std::make_shared<const ServerSongs>(std::move(*listed)); });
  if (!stillWanted()) co_return;
  const double syncedAt = now_();
  const auto lastScan = status ? status->lastScan : std::nullopt;
  Use(built, syncedAt, lastScan);
  state_ = State::Idle;
  Save(built, syncedAt, lastScan);
}

void ServerIndex::Use(std::shared_ptr<const ServerSongs> songs, double syncedAt, std::optional<std::string> lastScan) {
  songs_ = std::move(songs);
  syncedAt_ = syncedAt;
  lastScan_ = std::move(lastScan);
  memo_.clear();
  albumMemo_.clear();
  ++revision_;
  if (state_ == State::NotSetUp) state_ = State::Idle;
}

// No server is set up any more: nothing is on it, and nothing about it is kept.
void ServerIndex::Forget() {
  running_ = {};
  ++fetch_;
  if (songs_ || syncedAt_) ++revision_;
  songs_.reset();
  syncedAt_.reset();
  lastScan_.reset();
  memo_.clear();
  albumMemo_.clear();
  state_ = State::NotSetUp;
  DeleteSaved();
}

void ServerIndex::Save(std::shared_ptr<const ServerSongs> songs, double syncedAt, std::optional<std::string> lastScan) {
  if (path_.empty()) return;
  OnDisk([path = path_, songs = std::move(songs), syncedAt, lastScan = std::move(lastScan)] {
    json::Value list = json::Value::Array();
    for (const Entry& e : songs->Entries()) list.Push(e.Json());
    json::Value root = json::Value::Object();
    root.Set("version", Saved::kVersion).Set("syncedAt", syncedAt - dates::kReference);
    if (lastScan) root.Set("lastScan", *lastScan);
    root.Set("songs", std::move(list));
    files::Write(path, json::Write(root));
  });
}

void ServerIndex::DeleteSaved() {
  if (!path_.empty()) OnDisk([path = path_] { files::Remove(path); });
}

void ServerIndex::OnDisk(std::function<void()> work) {
  disk_ = async::Spawn([previous = disk_, work = std::move(work)]() -> Task<void> {
    if (previous) co_await previous;
    co_await async::OnWorker(work);
  });
}

} // namespace som
