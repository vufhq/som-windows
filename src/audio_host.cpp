#include "audio_host.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "json.h"
#include "music_server.h"

namespace som {
namespace {

std::string Number(double v) {
  char text[40];
  snprintf(text, sizeof text, "%.3f", std::isfinite(v) ? v : 0.0);
  return text;
}

} // namespace

AudioHost::AudioHost(MakeAudioDevice device, Timeouts timeouts) : timeouts_(timeouts), player_(std::move(device)) {
  player_.onChange = [this] { Changed(); };
}

AudioHost::~AudioHost() {
  for (const auto timer : {startTimer_, stallTimer_, timeTimer_}) async::CancelTimer(timer);
}

void AudioHost::Attach(std::function<void(const std::string&)> onMessage) {
  onMessage_ = std::move(onMessage);
  async::Post([this, alive = std::weak_ptr<int>(alive_)] { if (!alive.expired() && onMessage_) onMessage_(R"({"ev":"ready"})"); });
}

// --- Commands ---------------------------------------------------------------------------------------

void AudioHost::Send(const std::string& text) {
  const json::Value command = json::Value::Parse(text);
  const std::string name = command["cmd"].Str();
  if (name == "init") {
    volume_ = (float)command["volume"].Num(0.8);
    muted_ = command["muted"].Bool();
    ApplyVolume();
  } else if (name == "load") {
    const std::string url = command["url"].Str();
    if (url.empty()) return Error("library_failed", 0, "The stream address is invalid.");
    Load(url, command["autoplay"].Bool(), false, command["t"].Num());
  } else if (name == "play") {
    if (ended_) player_.Seek(0);
    ended_ = false;
    wantsToPlay_ = true;
    player_.Play();
    ReportState();
  } else if (name == "pause") {
    wantsToPlay_ = false;
    player_.Pause();
    ReportState();
  } else if (name == "seek") {
    Seek(command["t"].Num());
  } else if (name == "volume") {
    volume_ = (float)command["v"].Num(volume_);
    ApplyVolume();
    ReportVolume();
  } else if (name == "mute") {
    muted_ = command["on"].Bool();
    ApplyVolume();
    ReportVolume();
  }
}

void AudioHost::Load(const std::string& url, bool autoplay, bool transcoded, double start) {
  url_ = url;
  triedTranscoding_ = transcoded;
  wantsToPlay_ = autoplay;
  ended_ = ready_ = false;
  lastState_.clear();
  async::CancelTimer(std::exchange(stallTimer_, 0));
  async::CancelTimer(std::exchange(startTimer_, 0));
  startOffset_ = std::isfinite(start) ? std::max(0.0, start) : 0;
  if (!AudioTrack::Available()) {
    Clear();
    return Error("no_media", startOffset_, "Windows' media features aren't installed.");
  }
  player_.Load(url, headers ? headers(url) : net::Headers{}, startOffset_);
  ApplyVolume();
  // A stream that never gets going is as good as unreachable.
  startTimer_ = async::After(timeouts_.start, [this] {
    startTimer_ = 0;
    if (ready_ || player_.GetStatus() != AudioPlayer::Status::Opening) return;
    Clear();
    Error("library_unreachable", startOffset_, "Your music server didn't answer in time.");
  });
  if (onMessage_) onMessage_("{\"ev\":\"time\",\"t\":" + Number(startOffset_) + ",\"d\":0.000}");
  if (autoplay) player_.Play();
  ReportState();
}

void AudioHost::Seek(double seconds) {
  if (!std::isfinite(seconds) || player_.GetStatus() == AudioPlayer::Status::None) return;
  ended_ = false;
  player_.Seek(std::max(0.0, seconds));
  ReportTime();
}

// --- Watching the song ------------------------------------------------------------------------------

void AudioHost::Changed() {
  const auto status = player_.GetStatus();
  if (status == AudioPlayer::Status::Failed) return Failed(player_.ServerFailed());
  if (status == AudioPlayer::Status::Ready && !std::exchange(ready_, true)) {
    async::CancelTimer(std::exchange(startTimer_, 0));
    ReportTime();
  }
  if (player_.NoDevice() && wantsToPlay_) {
    wantsToPlay_ = false;
    Report("paused");
    return Error("no_output", Position(), "There's nothing to play through.");
  }
  if (player_.Ended()) {
    if (ended_) return;
    ended_ = true;
    WatchForStall();
    return Report("ended");
  }
  ReportState();
}

// The first failure of a file Windows can't decode gets one more try as a 320 kbps MP3 transcode;
// anything else is reported.
void AudioHost::Failed(bool network) {
  async::CancelTimer(std::exchange(startTimer_, 0));
  if (!network && !triedTranscoding_)
    if (const std::string transcoded = MusicServer::TranscodedStreamUrl(url_); !transcoded.empty())
      return Load(transcoded, wantsToPlay_, true, startOffset_);
  const double reached = Position();
  Clear();
  Error(network ? "library_unreachable" : "library_failed", reached,
        network ? "Your music server stopped answering." : "This file can't be played on this device.");
}

// How far the current song got: where it was asked to start, until it is ready to play.
double AudioHost::Position() const { return ready_ ? std::max(0.0, player_.Time()) : startOffset_; }

// Playback that was going has been waiting for data. If it still is after a while, the server counts as
// gone, and Player picks the song up again, perhaps at another address.
void AudioHost::WatchForStall() {
  const auto stalled = [this] { return wantsToPlay_ && !ended_ && ready_ && player_.GetControl() == AudioPlayer::Control::Waiting; };
  if (!stalled()) { async::CancelTimer(std::exchange(stallTimer_, 0)); return; }
  if (stallTimer_) return;
  stallTimer_ = async::After(timeouts_.stall, [this, stalled] {
    stallTimer_ = 0;
    if (!stalled()) return;
    const double reached = Position();
    Clear();
    Error("library_unreachable", reached, "Your music server stopped sending the song.");
  });
}

void AudioHost::Clear() {
  async::CancelTimer(std::exchange(stallTimer_, 0));
  async::CancelTimer(std::exchange(startTimer_, 0));
  async::CancelTimer(std::exchange(timeTimer_, 0));
  ready_ = false;
  player_.Clear();
}

// --- Events -----------------------------------------------------------------------------------------

void AudioHost::ReportState() {
  WatchForStall();
  KeepTime();
  if (player_.GetStatus() == AudioPlayer::Status::None) return Report("idle");
  if (ended_) return;
  switch (player_.GetControl()) {
    case AudioPlayer::Control::Playing: return Report("playing");
    case AudioPlayer::Control::Waiting: return Report("buffering");
    case AudioPlayer::Control::Paused: return Report("paused");
  }
}

void AudioHost::Report(const char* state) {
  if (lastState_ == state) return;
  lastState_ = state;
  // Player works out the time between reports, so it has to start from the right one.
  if (lastState_ == "playing" || lastState_ == "paused") ReportTime();
  if (onMessage_) onMessage_(std::string("{\"ev\":\"state\",\"state\":\"") + state + "\"}");
}

void AudioHost::KeepTime() {
  if (player_.GetControl() != AudioPlayer::Control::Playing) { async::CancelTimer(std::exchange(timeTimer_, 0)); return; }
  if (timeTimer_) return;
  timeTimer_ = async::After(0.25, [this] {
    timeTimer_ = 0;
    ReportTime();
    KeepTime();
  });
}

void AudioHost::ReportTime() {
  if (player_.GetStatus() == AudioPlayer::Status::None || !onMessage_) return;
  onMessage_("{\"ev\":\"time\",\"t\":" + Number(ready_ ? player_.Time() : startOffset_) + ",\"d\":" + Number(player_.Duration()) + "}");
}

void AudioHost::ReportVolume() {
  if (onMessage_) onMessage_("{\"ev\":\"volume\",\"volume\":" + Number(volume_) + ",\"muted\":" + (muted_ ? "true" : "false") + "}");
}

void AudioHost::Error(const char* code, double at, const char* message) {
  if (onMessage_) onMessage_(std::string("{\"ev\":\"error\",\"code\":\"") + code + "\",\"t\":" + Number(at) + ",\"message\":" + json::Quote(message) + "}");
}

} // namespace som
