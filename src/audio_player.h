#pragma once
#include <functional>
#include <memory>
#include <string>
#include "audio_track.h"
#include "net.h"

namespace som {

// What the sound comes out of: Windows' speakers or, in tests, a pretend pair. Used from one thread.
class AudioDevice {
public:
  virtual ~AudioDevice() = default;
  virtual bool Open(const AudioFormat& format) = 0; // stopped and empty; false when there is nothing to play through
  virtual int Queued() = 0; // frames given to it and not heard yet; negative when the device has gone
  virtual int Room() = 0;   // frames it can take now
  virtual void Write(const float* samples, int frames) = 0;
  virtual void Start() = 0;
  virtual void Stop() = 0;  // keeps what is queued
  virtual void Clear() = 0; // drops it; only while stopped
  virtual void Wait() = 0;  // until it could take more, or a moment has passed
};
using MakeAudioDevice = std::function<std::unique_ptr<AudioDevice>()>;

// The default device, following the listener to another when they plug in headphones or change it.
std::unique_ptr<AudioDevice> MakeSpeakers();

// Plays one song at a time from a URL: what som needs of AVPlayer. Used from the UI thread; decoding
// and output each have a thread of their own.
//
// Not Media Foundation's own IMFMediaEngineEx, for two reasons. It skips with the same readers that land
// seconds away from where they say (see AudioTrack), and it gives a stalled stream no state of its own,
// which som needs to tell a server that has gone from a song that is playing.
class AudioPlayer {
public:
  enum class Status { None, Opening, Ready, Failed }; // None: no song
  enum class Control { Paused, Waiting, Playing };    // Waiting: meant to play, but nothing has arrived

  explicit AudioPlayer(MakeAudioDevice device);
  ~AudioPlayer();
  AudioPlayer(const AudioPlayer&) = delete;

  void Load(const std::string& url, net::Headers headers, double start);
  void Clear();
  void Play();
  void Pause();
  void Seek(double seconds);
  void SetGain(float gain);

  Status GetStatus() const;
  bool ServerFailed() const; // it failed because of the server, not the file
  Control GetControl() const;
  bool Ended() const;        // it played to its end, and hasn't been moved since
  bool NoDevice() const;     // Play() found nothing to play through
  double Time() const;
  double Duration() const;   // 0 until it is known

  // On the UI thread, after any of the above has changed by itself.
  std::function<void()> onChange;

private:
  class Item;
  struct Core;
  std::shared_ptr<Core> core_;
  std::vector<std::shared_ptr<Item>> retired_; // closed, and finishing up
};

} // namespace som
