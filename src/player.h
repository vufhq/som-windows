#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include "audio_host.h"
#include "server_index.h"

namespace som {

// The queue and playback. Songs come from the catalog and stream from the listener's own music server
// through the host (AudioHost). ServerIndex says which songs the server has; the others are left out of
// anything the listener starts or queues. som itself hosts, extracts and downloads no audio.
class Player {
public:
  enum class RepeatMode { Off, All, One };
  // Whether the listener put a song in the queue, or autoplay added it to keep the music going.
  enum class Origin { Chosen, Autoplay };
  // One song the listener heard (or skipped), reported when playback moves off it.
  struct Played {
    Song song;
    Origin origin = Origin::Chosen;
    double listened = 0; // seconds into the song when it was left
    double duration = 0;
    bool finished = false; // it played to its end
  };
  struct QueueItem { uint64_t id = 0; Song song; Origin origin = Origin::Chosen; };

  // Without a server's list, nothing plays.
  explicit Player(ServerIndex* library = nullptr);
  ~Player();
  Player(const Player&) = delete;

  // Connect the host that plays songs. It reports `ready` when it can take commands.
  void Attach(PlayerHost* host);
  void OnMessage(const std::string& json);
  // Show `song` as the current track without playing it (the last session's song).
  void Restore(const Song& song);

  // Plays `list` from `start`, leaving out songs that aren't on the listener's server. If the song at
  // `start` isn't, the next one that is starts instead.
  void Play(const std::vector<Song>& list, int start, bool shuffle = false);
  // Play a song, or toggle it if it is already the current one.
  void PlayOrToggle(const std::vector<Song>& list, int index);
  void PlayNext(const Song& song);
  void AddToQueue(const Song& song);
  // Songs autoplay picked to follow the queue. They go after everything already queued, and if the last
  // song has already ended, the first of them starts at once.
  void AppendAutoplay(const std::vector<Song>& list);
  // Takes autoplay's songs out of Up Next, all of them or those matching.
  void RemoveQueuedAutoplay(const std::function<bool(const Song&)>& matching = {});
  // A place in the queue keeps its ID when it moves, even if the same song is queued twice.
  void MoveQueued(uint64_t id, uint64_t before); // zero means the end
  void RemoveQueued(uint64_t id);
  void PlayQueued(uint64_t id);
  void JumpAhead(int count); // skip to the song `count` places ahead in Up Next

  void Toggle();
  void Pause();
  void Next() { Advance(false, ShowPlaying()); }
  void Previous();
  void Seek(double seconds);
  void SetVolume(float volume);
  void ToggleMute();
  void ToggleShuffle();
  void CycleRepeat();

  const Song* Current() const;
  Origin CurrentOrigin() const;
  std::vector<QueueItem> Queue() const; // Up Next
  int RemainingCount() const;           // songs after the current one
  std::vector<Song> UpNext(size_t max) const;
  // The songs the listener chose for this session, in list order. Autoplay's own picks are left out.
  std::vector<Song> ChosenSongs() const;
  std::vector<Song> PlayedSongs() const; // already played in this session, most recent first
  // Bumped each time a new list starts, so answers meant for the last one can be told apart.
  int ListGeneration() const { return listGeneration_; }

  bool Loaded() const;      // the host has the current song
  bool Matching() const;    // finding the current song on the server
  bool ShowPlaying() const; // playing, or about to be
  bool IsPlayable(const Song& song) const; // it's on the listener's server, or som can't tell yet
  double DisplayTime() const;
  double Duration() const;
  float Volume() const { return volume_; }
  bool Muted() const { return muted_; }
  bool Shuffle() const { return shuffle_; }
  RepeatMode Repeat() const { return repeat_; }
  const std::string& Error() const { return error_; }
  int ErrorSerial() const { return errorSerial_; }

  void StartWithVolume(float volume) { volume_ = volume; } // the saved one, before attaching a host
  std::function<void(float)> onVolume;       // the listener changed it: to be saved
  std::function<void(const Song&)> onSongStarted;
  // A song stopped being the current one after it started playing: skipped, finished, or replaced.
  std::function<void(const Played&)> onSongLeft;
  // A song started with kRefillThreshold or fewer after it (or the queue already ran out) while repeat
  // is off: time to ask for more, before the music stops.
  std::function<void()> onRunningLow;
  static constexpr int kRefillThreshold = 2;

private:
  // What a lookup depended on: the server's settings and address, and its list of songs.
  struct Basis { int generation = 0, revision = 0; bool operator==(const Basis&) const = default; };
  struct Match {
    enum class State { None, Pending, Ready, Failed } state = State::None;
    std::string stream; // the file on the listener's server
    std::string failure;
    Basis basis;
  };

  void StreamFailed(const std::string& code, double at);
  void Skip(const std::string& message);
  void RouteLost(const MusicServer::Route& route);
  void Reload(double seconds, bool autoplay);
  std::string Unreachable() const;
  std::string Unplayable(const std::vector<Song>& songs) const;
  int Queue(const Song& song, Origin origin); // adds it to the list, not yet to the order
  int FindQueued(uint64_t id) const;          // its place in the order, or -1

  void LoadCurrent(bool autoplay);
  void SendLoad(const Song& song);
  void RequestMatch(const Song& song);
  static Task<void> Look(std::weak_ptr<Player*> self, ServerIndex* library, Song song);
  void OnLookup(const Song& song, const MusicServer::Resolution& resolution);
  void Advance(bool automatic, bool autoplay);
  void ReportLeaving();
  void CheckRunningLow();
  void ResumeIfWaiting();
  void Prefetch();
  Basis CurrentBasis() const;
  void DropIfStale(const Song& song);
  void DropReadyMatches();
  void Fail(const std::string& message);
  void ExpectPlaying();
  void Send(const std::string& json);

  std::shared_ptr<Player*> self_ = std::make_shared<Player*>(this);
  ServerIndex* const library_;
  PlayerHost* host_ = nullptr;
  bool hostReady_ = false; // the host has said it is ready for commands

  std::vector<Song> songs_;
  std::vector<uint64_t> queueIds_;
  std::vector<Origin> origins_;
  std::vector<int> order_;
  int position_ = -1;
  uint64_t nextQueueId_ = 1;
  int listGeneration_ = 0;

  float volume_ = 0.8f;
  bool muted_ = false, shuffle_ = false;
  RepeatMode repeat_ = RepeatMode::Off;
  std::string error_;
  int errorSerial_ = 0;

  std::string state_ = "idle";
  double time_ = 0, duration_ = 0, timeReportedAt_ = 0, intentUntil_ = -1;
  bool autoplay_ = false;
  int64_t loadedSong_ = 0, startedSong_ = 0;
  int failures_ = 0;
  std::unordered_map<int64_t, Match> matches_;
  int64_t retried_ = 0;  // the song whose stream was tried again after the server stopped answering
  double resumeAt_ = 0;  // where the next load starts, when it picks up a song already under way
  std::optional<std::pair<Song, Origin>> startedEntry_; // the song that started playing, for onSongLeft
  bool waitingForMore_ = false; // the last song ended with nothing after it
};

} // namespace som
