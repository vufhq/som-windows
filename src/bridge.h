#pragma once
#include <array>
#include <string>
#include <vector>
#include "tracks.h"

namespace som {

class PlayerHost;

struct PlaybackState {
  bool ready = false;          // the player page is up and initialized
  std::string state = "loading"; // idle | loading | playing | paused | ended | buffering | error
  int index = 0;               // current track in kTracks
  double time = 0;             // seconds, as last reported
  float volume = 0.8f;
  bool muted = false;
  bool shuffle = false;
  std::string repeat = "off";  // off | all | one
  std::vector<int> upcoming;
  std::string error;           // friendly text for the latest error
  int errorSerial = 0;         // bumps on every error, so the UI can show each one once
};

// The native side of the player protocol (see web/player.js). Commands go out as JSON web
// messages; state comes back the same way.
class Bridge {
public:
  void Attach(PlayerHost* host) { host_ = host; }
  void SetStart(int index, float volume);
  void OnMessage(const std::string& json);

  void Play(int index);
  void Toggle();
  void Pause();
  void Next();
  void Previous();
  void Seek(double seconds);
  void SetVolume(float volume);
  void ToggleMute();
  void ToggleShuffle();
  void CycleRepeat();

  const PlaybackState& State() const { return state_; }
  // Playing, or about to be: a play or skip was just requested and has not settled yet.
  bool ShowPlaying() const;
  // The position smoothed between the page's quarter-second reports.
  double DisplayTime() const;
  double Duration(int index) const { return durations_[index]; }
  double Duration() const { return durations_[state_.index]; }

private:
  void Send(const std::string& json);
  void ExpectPlaying();

  PlayerHost* host_ = nullptr;
  PlaybackState state_;
  std::array<double, kTracks.size()> durations_{};
  double timeReportedAt_ = 0;
  double intentUntil_ = -1;
};

} // namespace som
