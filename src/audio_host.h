#pragma once
#include <functional>
#include <string>
#include "async.h"
#include "audio_player.h"
#include "net.h"

namespace som {

// Whatever plays songs for Player, by JSON commands and events.
class PlayerHost {
public:
  virtual ~PlayerHost() = default;
  // It says `ready`, on the queue's next turn, when it can take commands.
  virtual void Attach(std::function<void(const std::string& json)> onMessage) = 0;
  virtual void Send(const std::string& json) = 0;
};

// Plays songs from the listener's own music server, driven by Player through JSON commands and answering
// with JSON events.
//
// Commands: `init` (`volume`, `muted`), `load` (`url`, `autoplay`, and `t` to start partway in), `play`,
// `pause`, `seek` (`t`), `volume` (`v`), `mute` (`on`). Events: `ready`, `state` (`idle`, `buffering`,
// `playing`, `paused`, `ended`), `time` (`t`, `d`), `volume`, and `error` with code `library_failed` (the
// file won't play) or `library_unreachable` (the server stopped answering, or playback stalled), with
// `t`, how far the song had got. Two codes are Windows' own: `no_output` (no speakers or headphones) and
// `no_media` (an "N" edition without its media features).
//
// Nothing is saved: the song streams from the listener's server, and URLs are never logged. A server
// behind Cloudflare Access gets its token in headers.
class AudioHost : public PlayerHost {
public:
  struct Timeouts {
    double start = 6;  // for a new stream to start before the server counts as unreachable
    double stall = 10; // for playback to wait for data, once going, before the server counts as gone
  };

  AudioHost() : AudioHost(MakeSpeakers, Timeouts{}) {}
  AudioHost(MakeAudioDevice device, Timeouts timeouts);
  ~AudioHost() override;

  // What a request to the listener's server has to carry besides the URL, such as an access token. The
  // headers never pass through commands.
  std::function<net::Headers(const std::string& url)> headers;

  void Attach(std::function<void(const std::string& json)> onMessage) override;
  void Send(const std::string& json) override;

private:
  void Load(const std::string& url, bool autoplay, bool transcoded, double start);
  void Seek(double seconds);
  void ApplyVolume() { player_.SetGain(muted_ ? 0 : volume_); }
  void Changed();
  void Failed(bool network);
  double Position() const;
  void WatchForStall();
  void Clear();

  void ReportState();
  void Report(const char* state);
  void ReportTime();
  void ReportVolume();
  void Error(const char* code, double at, const char* message);
  void KeepTime(); // reports the time every quarter of a second while it moves

  const Timeouts timeouts_;
  AudioPlayer player_;
  std::function<void(const std::string&)> onMessage_;
  std::shared_ptr<int> alive_ = std::make_shared<int>(); // for what is still queued when this goes
  std::string url_;
  bool triedTranscoding_ = false;
  double startOffset_ = 0; // where the current song was asked to start
  bool wantsToPlay_ = false;
  float volume_ = 0.8f;
  bool muted_ = false;
  std::string lastState_;
  bool ready_ = false; // the current song can play
  bool ended_ = false; // so the pause that follows isn't reported over `ended`
  async::TimerId startTimer_ = 0, stallTimer_ = 0, timeTimer_ = 0;
};

} // namespace som
