#pragma once
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>
#include "async.h"
#include "music_server.h"
#include "server_music.h"

struct _TIME_ZONE_INFORMATION;

namespace som {

// The server's whole list, arranged: by cleaned song and album title, so a catalog song or album is only
// compared with the entries it could be, and as the server's own albums, artists, genres and decades.
// Never changes once built, so it can be built on another thread.
class ServerSongs {
public:
  explicit ServerSongs(std::vector<MusicServer::Entry> entries);
  ServerSongs(const ServerSongs&) = delete;

  int Count() const { return (int)entries_.size(); }
  const std::vector<MusicServer::Entry>& Entries() const { return entries_; }
  const std::vector<ServerAlbum>& Albums() const { return albums_; }     // A to Z by title
  const std::vector<ServerArtist>& Artists() const { return artists_; }  // everyone credited, A to Z
  const std::vector<ServerGenre>& Genres() const { return genres_; }     // most albums first, then A to Z
  const std::vector<ServerDecade>& Decades() const { return decades_; }  // newest first

  const MusicServer::Entry* EntryFor(const Song& song) const;
  // The server album a song is on: its own, or that of the server's copy of it.
  std::optional<int64_t> AlbumIdOf(const Song& song) const;
  const ServerAlbum* AlbumWith(int64_t id) const;
  const ServerArtist* ArtistWith(int64_t id) const;
  const ServerArtist* ArtistNamed(const std::string& name) const;
  const ServerGenre* GenreWith(const std::string& id) const;
  // Whether any of an album's songs is here: it's one of the server's own, or an entry's album has its
  // title and its lead artist (anyone, for a compilation). A single also counts when its song is on the
  // server on another album.
  bool HasSongsFrom(const Album& album) const;

  // The genres a tag names: "Rock; Pop" and "Rock, Pop" are two, "R&B/Soul" is one.
  static std::vector<std::string> GenreNames(const std::string& tag);

private:
  using Entries_ = std::vector<const MusicServer::Entry*>;
  std::vector<MusicServer::Entry> entries_;
  std::vector<ServerAlbum> albums_;
  std::vector<ServerArtist> artists_;
  std::vector<ServerGenre> genres_;
  std::vector<ServerDecade> decades_;
  std::unordered_map<std::string, Entries_> byTitle_, byAlbum_;
  std::unordered_map<int64_t, const MusicServer::Entry*> bySongId_;
  std::unordered_map<int64_t, int> albumAt_, artistAt_;
  std::unordered_map<std::string, int> artistNamed_, genreAt_;
  std::unordered_map<int64_t, int64_t> albumOfSong_;
};

// What's on the listener's music server, kept on this PC so every catalog song can be shown as playable or
// not at a glance, and played without searching first.
//
// The list comes from OpenSubsonic's empty search, a page at a time. Only what matching needs is kept, in
// %LOCALAPPDATA%\som: never the server's address, key or access token. It is fetched again at launch and
// when som comes back to the front (at most every 15 minutes, and only if the server has rescanned since,
// when it says), when asked to, and whenever the server settings change.
class ServerIndex {
public:
  struct Availability {
    enum class Kind { Available, Missing, Unknown }; // Unknown: no list yet, so it's looked up when it plays
    Kind kind = Kind::Unknown;
    std::string id; // the server's own, when available
    bool operator==(const Availability&) const = default;
  };
  enum class State {
    NotSetUp, // no music server, so nothing can play
    Idle,
    Syncing,
    Failed,   // the last attempt didn't finish; any earlier list is still used
  };
  enum class Refresh {
    Automatic, // at launch and back in front: only after kRefreshInterval, and if the server has rescanned
    Check,     // asked for: only if the server has rescanned, or doesn't say
    Full,      // the whole list, whatever the server says
  };
  static constexpr int kPageSize = 500;
  static constexpr int kMaxPages = 2000; // keeps a server that ignores the offset from being asked forever
  static constexpr double kRefreshInterval = 15 * 60;

  // `path` is where the list is kept; nowhere when empty. `now` is the time, in seconds since 1970.
  explicit ServerIndex(MusicServer& server, std::wstring path = {}, std::function<double()> now = {});
  ServerIndex(const ServerIndex&) = delete;
  static std::wstring DefaultPath();

  MusicServer& Server() const { return server_; }
  State GetState() const { return state_; }
  const std::shared_ptr<const ServerSongs>& Songs() const { return songs_; } // null until a list has loaded
  std::optional<int> Count() const { return songs_ ? std::optional(songs_->Count()) : std::nullopt; }
  std::optional<double> SyncedAt() const { return syncedAt_; }
  int Revision() const { return revision_; } // bumped whenever the list changes or goes away

  const Availability& AvailabilityOf(const Song& song) const;
  // Whether it can be shown and played: it's on the server, or som can't tell yet.
  bool IsOnServer(const Song& song) const { return AvailabilityOf(song).kind != Availability::Kind::Missing; }
  // True while the list hasn't loaded; false with no server set up.
  bool HasSongsFrom(const Album& album) const;
  std::vector<Song> OnServer(const std::vector<Song>& songs) const;
  std::vector<Album> OnServer(const std::vector<Album>& albums) const;

  const std::vector<ServerAlbum>& Albums() const;
  const std::vector<ServerArtist>& Artists() const;
  const std::vector<ServerGenre>& Genres() const;
  const std::vector<ServerDecade>& Decades() const;
  const ServerAlbum* AlbumWith(int64_t id) const { return songs_ ? songs_->AlbumWith(id) : nullptr; }
  const ServerArtist* ArtistWith(int64_t id) const { return songs_ ? songs_->ArtistWith(id) : nullptr; }
  const ServerGenre* GenreWith(const std::string& id) const { return songs_ ? songs_->GenreWith(id) : nullptr; }
  const ServerDecade* DecadeOf(int year) const;

  using AlbumList = std::vector<const ServerAlbum*>; // good until the list changes
  AlbumList AlbumsWith(const std::vector<int64_t>& ids) const; // those still on the server, in this order
  struct ArtistAlbums { AlbumList own, appearsOn; };
  ArtistAlbums AlbumsOf(const ServerArtist& artist) const; // each newest first
  std::vector<Song> SongsOf(const ServerArtist& artist) const; // their albums', then theirs on others'
  // Up to `limit` songs by the artist called this, one from each of their albums in turn.
  std::vector<Song> SongsByArtistNamed(const std::string& name, int limit) const;
  // Albums by the artists named, strongest first, leaving out any the played songs are from: each
  // artist's newest, then each one's next, and so on.
  AlbumList AlbumsByArtistsNamed(const std::vector<std::string>& names, const std::vector<Song>& played, int limit) const;
  // Albums none of the played songs are from, in a random order that holds for one seed. Playing one
  // leaves the others where they were.
  AlbumList AlbumsToTry(const std::vector<Song>& played, const std::set<int64_t>& excluding, uint64_t seed, int limit) const;
  // The same all day and different the next.
  static uint64_t DaySeed(double date, const _TIME_ZONE_INFORMATION* zone = nullptr);

  // Where a song streams from: its entry in the list or, before there is one, a search of the server.
  Task<MusicServer::Resolution> StreamFor(Song song);

  // Reads the list kept from last time, off the UI thread.
  Task<void> LoadSaved();
  // Fetches the list again if `kind` calls for it. The fetch under way, if any; otherwise an empty Task.
  Task<void> RefreshList(Refresh kind = Refresh::Automatic);
  // The server settings changed. The old list is still used until the new one arrives, but isn't kept for
  // next time, as it may be from another server.
  void SettingsChanged();
  Task<void> Flush(); // waits for the saved list to be written or removed

private:
  struct Saved;
  Task<void> Sync(Refresh kind, int id);
  void Use(std::shared_ptr<const ServerSongs> songs, double syncedAt, std::optional<std::string> lastScan);
  void Forget();
  void Save(std::shared_ptr<const ServerSongs> songs, double syncedAt, std::optional<std::string> lastScan);
  void DeleteSaved();
  void OnDisk(std::function<void()> work);
  std::vector<std::vector<Song>> SongLists(const ServerArtist& artist) const;

  MusicServer& server_;
  std::wstring path_;
  std::function<double()> now_;
  State state_;
  std::shared_ptr<const ServerSongs> songs_;
  std::optional<double> syncedAt_;
  std::optional<std::string> lastScan_;
  int revision_ = 0;
  mutable std::unordered_map<int64_t, Availability> memo_; // answers already worked out for this list
  mutable std::unordered_map<int64_t, bool> albumMemo_;
  Task<void> running_;
  int fetch_ = 0; // bumped by each fetch and settings change, so an older one can tell it's no longer wanted
  Task<void> disk_; // reads and writes of the saved list, one after another
  bool hasLoadedSaved_; // automatic refreshes wait for it, so nothing is fetched just because it wasn't read yet
};

} // namespace som
