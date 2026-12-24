#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include "account.h"
#include "audio_host.h"
#include "autoplay.h"
#include "catalog.h"
#include "library.h"
#include "listening_log.h"
#include "lyrics.h"
#include "music_server.h"
#include "network_watch.h"
#include "player.h"
#include "playlist_store.h"
#include "server_index.h"
#include "settings.h"

namespace som {

// A short confirmation, such as "Added to Night drive".
struct Notice {
  std::string message;
  int serial = 0;
};

// Everything behind the interface, wired together: the catalog, the library and the player. Songs
// stream from the listener's own music server, and `serverIndex` knows which ones it has. It also holds
// the listener's som account and the playlists that belong to it.
class AppModel {
public:
  // What it reaches outside the app. Tests pass their own.
  struct Outside {
    MakeAudioDevice speakers = MakeSpeakers;
    MusicServer::Request music;
    std::optional<SupabaseConfig> project = SupabaseConfig::FromBuild();
    Account::Request account;
    Catalog::Fetch catalog;
    Lyrics::Fetch lyrics;
    bool watchNetwork = true;
  };
  AppModel() : AppModel(Outside{}) {}
  explicit AppModel(Outside outside);
  ~AppModel();
  AppModel(const AppModel&) = delete;

  Settings settings;
  Catalog catalog;
  Lyrics lyrics;
  MusicLibrary library;
  MusicServer musicServer;
  ServerIndex serverIndex; // the songs on the listener's music server
  AudioHost audioHost;
  Player player;
  Account account;
  PlaylistStore playlists;
  ListeningLog listening; // what the listener skips and hears out on this PC, for recommendations
  Blocklist blocklist;    // "Not interested": songs and artists recommendations leave out
  Autoplay autoplay;
  ForYou forYou;

  // Windows has brought som to the front, perhaps somewhere else: chooses between the home and away
  // addresses afresh, and looks for songs added to the server meanwhile.
  void BecameActive();
  // Points the music server at what Settings holds now: the home and away addresses, and the key and any
  // access token among the secrets. Its list of songs is fetched again, and songs already looked up are
  // looked up again when they next load.
  void ApplyMusicServerSettings();
  std::function<void()> onServerChanged; // covers from the old server are to be dropped

  bool IsLiked(const Song& song) const { return library.IsLiked(song.id); }
  void ToggleLike(const Song& song) { library.ToggleLike(song); }

  // Plays the album now if it has loaded, otherwise as soon as it arrives. Pauses or resumes it when it
  // is the one in the player.
  void PlayAlbum(int64_t id);

  Task<void> SignOut();
  // Adds the songs to a playlist, and says so.
  void AddToPlaylist(const std::vector<Song>& songs, const Uuid& id);

  void SetAutoplay(bool enabled); // and saves the setting
  // The artists the listener plays, likes and keeps in playlists most, strongest first.
  std::vector<ArtistRef> TopArtists(size_t limit) const;
  // Leaves the song, or everything by its artist, out of For you and autoplay from now on, and skips it if
  // autoplay is playing it.
  void NotInterested(const Song& song);
  void NotInterestedInArtistOf(const Song& song);

  void Announce(std::string message);
  const Notice& GetNotice() const { return notice_; }

  void SaveSettingsSoon(); // a slider moves many times a second
  void SaveSettingsNow();

private:
  static std::optional<MusicServer::Configuration> ServerConfiguration(const Settings& settings);
  Account::Storage AccountStorage();
  void AccountChanged();
  Autoplay::Sources Sources() { return {player, catalog, library, playlists, listening, blocklist, serverIndex}; }
  void DropFromRecommendations(const std::function<bool(const Song&)>& matches);
  Task<void> PlayAlbumWhenLoaded(int64_t id, CancelToken cancel);

  std::shared_ptr<int> alive_ = std::make_shared<int>(); // for what is still queued when this goes
  NetworkWatch networkWatch_;
  CancelToken albumPlay_;
  Notice notice_;
  async::TimerId saving_ = 0;
};

} // namespace som
