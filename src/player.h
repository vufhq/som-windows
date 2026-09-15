#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>
#include "catalog.h"

namespace som {

class PlayerHost;

// The queue and playback. Songs come from the catalog; each one is matched to its official YouTube
// upload through som's API (/api/match) just before it plays, and the page (web/player.js) plays
// that video behind the native artwork and transport presentation.
class Player {
public:
  void Attach(PlayerHost* host, float volume);
  void OnMessage(const std::string& json);
  // Show `song` as the current track without playing it (the last session's song).
  void Restore(const Song& song);

  void PlayList(const std::vector<Song>& songs, int start, bool shuffle = false);
  void PlayNext(const Song& song);
  void AddToQueue(const Song& song);
  void JumpAhead(int count); // skip to the song `count` places ahead in Up Next
  // Queue occurrence IDs remain stable when reordered, even for duplicate songs.
  struct QueueItem { uint64_t id; Song song; };
  std::vector<QueueItem> Queue() const;
  void MoveQueued(uint64_t id, uint64_t beforeId); // zero means the end
  void RemoveQueued(uint64_t id);
  void PlayQueued(uint64_t id);

  void Toggle();
  void Pause();
  void Next();
  void Previous();
  void Seek(double seconds);
  void SetVolume(float volume);
  void ToggleMute();
  void ToggleShuffle();
  void CycleRepeat();

  const Song* Current() const;
  std::vector<const Song*> UpNext(size_t max) const;
  bool Loaded() const;      // the current song's video is in the player
  bool Matching() const;    // looking up the current song's YouTube upload
  bool ShowPlaying() const; // playing, or about to be
  double DisplayTime() const;
  double Duration() const;
  float Volume() const { return volume_; }
  bool Muted() const { return muted_; }
  bool Shuffle() const { return shuffle_; }
  const std::string& Repeat() const { return repeat_; }
  const std::string& Error() const { return error_; }
  int ErrorSerial() const { return errorSerial_; }

  std::function<void(const Song&)> onSongStarted;

private:
  struct Match {
    enum class State { None, Pending, Ready, Failed } state = State::None;
    std::vector<std::string> videos; // best first
    size_t next = 0;
    std::string failure;
  };

  void LoadCurrent(bool autoplay);
  void SendLoad(const Song& song);
  void RequestMatch(const Song& song);
  void OnMatch(int64_t songId, int status, const std::string& body);
  void Advance(bool automatic, bool autoplay);
  void Prefetch();
  void Fail(const std::string& message);
  void ExpectPlaying();
  void Send(const std::string& json);

  PlayerHost* host_ = nullptr;
  bool ready_ = false;
  std::string state_ = "idle";
  double time_ = 0, duration_ = 0, timeReportedAt_ = 0, intentUntil_ = -1;
  float volume_ = 0.8f;
  bool muted_ = false;
  bool shuffle_ = false;
  std::string repeat_ = "off";
  std::vector<Song> songs_;
  std::vector<int> order_;
  std::vector<uint64_t> queueIds_;
  uint64_t nextQueueId_ = 1;
  int pos_ = -1;
  bool autoplay_ = false;
  int64_t loadedSong_ = 0, startedSong_ = 0;
  int failures_ = 0;
  std::unordered_map<int64_t, Match> matches_;
  std::string error_;
  int errorSerial_ = 0;
};

} // namespace som
