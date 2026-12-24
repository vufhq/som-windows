#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include "audio_host.h"
#include "catalog.h"
#include "library.h"
#include "lyrics.h"
#include "music_server.h"
#include "player.h"
#include "server_index.h"
#include "settings.h"

namespace som {

// A short confirmation, such as "Added to Night drive".
struct Notice {
  std::string message;
  int serial = 0;
};

// Everything behind the interface, wired together: the catalog, the library and the player. Songs
// stream from the listener's own music server, and `serverIndex` knows which ones it has.
class AppModel {
public:
  // Tests pass speakers and a music server of their own.
  explicit AppModel(MakeAudioDevice speakers = MakeSpeakers, MusicServer::Request music = {});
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

  void Announce(std::string message);
  const Notice& GetNotice() const { return notice_; }

  void SaveSettingsSoon(); // a slider moves many times a second
  void SaveSettingsNow();

private:
  static std::optional<MusicServer::Configuration> ServerConfiguration(const Settings& settings);
  Task<void> PlayAlbumWhenLoaded(int64_t id, CancelToken cancel);

  std::shared_ptr<int> alive_ = std::make_shared<int>(); // for what is still queued when this goes
  CancelToken albumPlay_;
  Notice notice_;
  async::TimerId saving_ = 0;
};

} // namespace som
