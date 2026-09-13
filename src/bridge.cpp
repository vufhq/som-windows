#include "bridge.h"
#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <cstdio>
#include "imgui.h"
#include "json.h"
#include "webview.h"

namespace som {
namespace {

double Now() { return ImGui::GetCurrentContext() ? ImGui::GetTime() : 0.0; }

// %LOCALAPPDATA%\som\player.log: what the player page reported this session (not time ticks).
void Log(const std::string& line) {
  static const std::wstring path = [] {
    PWSTR local = nullptr;
    std::wstring p;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) {
      p = std::wstring(local) + L"\\som";
      CreateDirectoryW(p.c_str(), nullptr);
      p += L"\\player.log";
      DeleteFileW(p.c_str()); // one session per log
    }
    CoTaskMemFree(local);
    return p;
  }();
  if (path.empty()) return;
  if (FILE* f = _wfopen(path.c_str(), L"a")) {
    fprintf(f, "%8.2f  %s\n", Now(), line.c_str());
    fclose(f);
  }
}

std::string Number(double v) {
  char buf[32];
  snprintf(buf, sizeof buf, "%.3f", v);
  return buf;
}

std::string FriendlyError(const std::string& code, const std::string& message) {
  if (code == "embed_not_allowed") return "This song can't be played outside YouTube. Skipping to the next one.";
  if (code == "not_found") return "This song isn't available on YouTube anymore. Skipping to the next one.";
  if (code == "load_failed") return "YouTube couldn't be reached. Check your connection and try again.";
  if (code == "host") return message;
  return "This track is unavailable right now. Try another one.";
}

} // namespace

void Bridge::SetStart(int index, float volume) {
  state_.index = std::clamp(index, 0, (int)kTracks.size() - 1);
  state_.volume = volume;
  for (size_t i = 0; i < kTracks.size(); ++i) durations_[i] = kTracks[i].duration;
}

void Bridge::OnMessage(const std::string& text) {
  json::Object m;
  if (!json::ParseObject(text, m)) { Log("unparsed: " + text); return; }
  const std::string ev = m.Str("ev");
  if (ev != "time") Log(text);

  if (ev == "ready") {
    state_.ready = true;
    std::string tracks;
    for (size_t i = 0; i < kTracks.size(); ++i) {
      if (i) tracks += ",";
      tracks += "{\"id\":" + json::Quote(kTracks[i].id) + ",\"title\":" + json::Quote(kTracks[i].title) +
                ",\"artist\":" + json::Quote(kTracks[i].artist) + "}";
    }
    Send("{\"cmd\":\"init\",\"index\":" + std::to_string(state_.index) + ",\"volume\":" + Number(state_.volume) +
         ",\"tracks\":[" + tracks + "]}");
  } else if (ev == "state") {
    state_.state = m.Str("state");
    if (state_.state == "playing") { intentUntil_ = -1; }
    if (state_.state == "playing" || state_.state == "paused") timeReportedAt_ = Now();
  } else if (ev == "time") {
    state_.time = m.Num("t");
    timeReportedAt_ = Now();
    if (const double d = m.Num("d"); d > 0) durations_[state_.index] = d;
  } else if (ev == "track") {
    if (const int i = TrackIndex(m.Str("id").c_str()); i >= 0) state_.index = i;
    state_.time = 0;
    timeReportedAt_ = Now();
  } else if (ev == "queue") {
    if (const int i = TrackIndex(m.Str("current").c_str()); i >= 0) state_.index = i;
    state_.shuffle = m.Bool("shuffle");
    state_.repeat = m.Str("repeat", "off");
    state_.upcoming.clear();
    const std::string ids = m.Str("upcoming");
    for (size_t start = 0; start < ids.size();) {
      size_t end = ids.find(',', start);
      if (end == std::string::npos) end = ids.size();
      if (const int i = TrackIndex(ids.substr(start, end - start).c_str()); i >= 0) state_.upcoming.push_back(i);
      start = end + 1;
    }
  } else if (ev == "volume") {
    state_.volume = (float)m.Num("volume", state_.volume);
    state_.muted = m.Bool("muted");
  } else if (ev == "error") {
    state_.error = FriendlyError(m.Str("code"), m.Str("message"));
    ++state_.errorSerial;
    intentUntil_ = -1;
  }
}

bool Bridge::ShowPlaying() const {
  if (state_.state == "playing" || state_.state == "buffering") return true;
  return intentUntil_ > Now();
}

double Bridge::DisplayTime() const {
  double t = state_.time;
  if (state_.state == "playing") t += Now() - timeReportedAt_;
  return std::clamp(t, 0.0, std::max(0.0, Duration()));
}

void Bridge::ExpectPlaying() {
  // Keep showing "playing" through a load or skip. If playback never starts (network, an
  // unplayable video) the page's real state takes over after a few seconds.
  intentUntil_ = Now() + 5.0;
}

void Bridge::Play(int index) {
  state_.index = index;
  state_.time = 0;
  ExpectPlaying();
  Send("{\"cmd\":\"play\",\"index\":" + std::to_string(index) + "}");
}

void Bridge::Toggle() {
  if (ShowPlaying()) Pause();
  else {
    ExpectPlaying();
    Send("{\"cmd\":\"resume\"}");
  }
}

void Bridge::Pause() {
  intentUntil_ = -1;
  if (state_.state == "playing" || state_.state == "buffering") {
    state_.time = DisplayTime();
    state_.state = "paused";
  }
  Send("{\"cmd\":\"pause\"}");
}

void Bridge::Next() {
  if (ShowPlaying()) ExpectPlaying();
  Send("{\"cmd\":\"next\"}");
}

void Bridge::Previous() {
  if (ShowPlaying()) ExpectPlaying();
  Send("{\"cmd\":\"previous\"}");
}

void Bridge::Seek(double seconds) {
  state_.time = seconds;
  timeReportedAt_ = Now();
  Send("{\"cmd\":\"seek\",\"t\":" + Number(seconds) + "}");
}

void Bridge::SetVolume(float volume) {
  state_.volume = std::clamp(volume, 0.0f, 1.0f);
  Send("{\"cmd\":\"volume\",\"v\":" + Number(state_.volume) + "}");
  if (state_.muted && state_.volume > 0) {
    state_.muted = false;
    Send("{\"cmd\":\"mute\",\"on\":false}");
  }
}

void Bridge::ToggleMute() {
  state_.muted = !state_.muted;
  Send(std::string("{\"cmd\":\"mute\",\"on\":") + (state_.muted ? "true" : "false") + "}");
}

void Bridge::ToggleShuffle() {
  state_.shuffle = !state_.shuffle;
  Send(std::string("{\"cmd\":\"shuffle\",\"on\":") + (state_.shuffle ? "true" : "false") + "}");
}

void Bridge::CycleRepeat() {
  state_.repeat = state_.repeat == "off" ? "all" : state_.repeat == "all" ? "one" : "off";
  Send("{\"cmd\":\"repeat\",\"mode\":" + json::Quote(state_.repeat) + "}");
}

void Bridge::Send(const std::string& json) {
  if (json.find("\"cmd\":\"volume\"") == std::string::npos) Log("-> " + json.substr(0, 160));
  if (host_ && state_.ready) host_->Send(json);
}

} // namespace som
