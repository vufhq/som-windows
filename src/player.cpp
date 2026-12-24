#include "player.h"
#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <random>
#include "imgui.h"
#include "json.h"
#include "legacy_net.h"
#include "net.h"
#include "webview.h"

namespace som {
namespace {

double Now() { return ImGui::GetCurrentContext() ? ImGui::GetTime() : 0.0; }

// %LOCALAPPDATA%\som\player.log: what the player page and the match service said this session.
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
  FILE* f = nullptr;
  if (_wfopen_s(&f, path.c_str(), L"a") == 0 && f) {
    fprintf(f, "%8.2f  %s\n", Now(), line.c_str());
    fclose(f);
  }
}

std::string Number(double v) {
  char buf[32];
  snprintf(buf, sizeof buf, "%.3f", v);
  return buf;
}

std::mt19937& Rng() {
  static std::mt19937 rng{std::random_device{}()};
  return rng;
}

} // namespace

void Player::Attach(PlayerHost* host, float volume) {
  host_ = host;
  volume_ = volume;
}

void Player::Restore(const Song& song) {
  songs_ = {song};
  order_ = {0};
  queueIds_ = {nextQueueId_++};
  pos_ = 0;
  duration_ = song.durationMs / 1000.0;
}

const Song* Player::Current() const {
  return pos_ >= 0 && pos_ < (int)order_.size() ? &songs_[order_[pos_]] : nullptr;
}

std::vector<const Song*> Player::UpNext(size_t max) const {
  std::vector<const Song*> out;
  for (int i = pos_ + 1; i < (int)order_.size() && out.size() < max; ++i) out.push_back(&songs_[order_[i]]);
  return out;
}

bool Player::Loaded() const {
  const Song* s = Current();
  return s && loadedSong_ == s->id;
}

bool Player::Matching() const {
  const Song* s = Current();
  if (!s) return false;
  auto it = matches_.find(s->id);
  return it != matches_.end() && it->second.state == Match::State::Pending;
}

bool Player::ShowPlaying() const {
  if (state_ == "playing" || state_ == "buffering") return true;
  if (autoplay_ && Matching()) return true;
  return intentUntil_ > Now();
}

double Player::Duration() const {
  if (duration_ > 0) return duration_;
  const Song* s = Current();
  return s ? s->durationMs / 1000.0 : 0.0;
}

double Player::DisplayTime() const {
  double t = time_;
  if (state_ == "playing") t += Now() - timeReportedAt_;
  return std::clamp(t, 0.0, std::max(0.0, Duration()));
}

void Player::OnMessage(const std::string& text) {
  bool ok = false;
  const json::Value m = json::Value::Parse(text, &ok);
  if (!ok) return;
  const std::string ev = m["ev"].Str();
  if (ev != "time") Log(text);

  if (ev == "ready") {
    ready_ = true;
    Send("{\"cmd\":\"init\",\"volume\":" + Number(volume_) + ",\"muted\":" + (muted_ ? "true" : "false") + "}");
    // A play pressed before the page was up, or a song the page lost when it reloaded.
    if (Current() && (autoplay_ || loadedSong_ || Matching())) LoadCurrent(autoplay_);
  } else if (ev == "reloading") {
    // The page died and is starting again: nothing is loaded until it reports ready.
    ready_ = false;
    state_ = "idle";
    loadedSong_ = 0;
    intentUntil_ = -1;
    autoplay_ = false;
  } else if (ev == "state") {
    state_ = m["state"].Str();
    if (state_ == "playing") {
      intentUntil_ = -1;
      failures_ = 0;
      timeReportedAt_ = Now();
      if (const Song* s = Current(); s && startedSong_ != s->id) {
        startedSong_ = s->id;
        if (onSongStarted) onSongStarted(*s);
      }
      Prefetch();
    } else if (state_ == "paused") {
      timeReportedAt_ = Now();
    } else if (state_ == "ended") {
      Advance(true, true);
    }
  } else if (ev == "time") {
    time_ = m["t"].Num();
    timeReportedAt_ = Now();
    if (const double d = m["d"].Num(); d > 0) duration_ = d;
  } else if (ev == "volume") {
    volume_ = (float)m["volume"].Num(volume_);
    muted_ = m["muted"].Bool();
  } else if (ev == "error") {
    const std::string code = m["code"].Str();
    const Song* s = Current();
    if (s && (code == "embed_not_allowed" || code == "not_found" || code == "html5_error" || code == "invalid_parameter")) {
      Match& match = matches_[s->id];
      if (++match.next < match.videos.size()) { SendLoad(*s); return; } // the next-best upload
      match.state = Match::State::Failed;
      match.failure = "This song can't be played through YouTube.";
      Fail(match.failure + " Skipping to the next one.");
      if (++failures_ < (int)order_.size()) Advance(false, true);
      else { intentUntil_ = -1; autoplay_ = false; }
      return;
    }
    Fail(code == "load_failed" ? "YouTube couldn't be reached. Check your connection and try again."
                               : "This song is unavailable right now. Try another one.");
    intentUntil_ = -1;
    autoplay_ = false;
  }
}

void Player::PlayList(const std::vector<Song>& songs, int start, bool shuffle) {
  if (songs.empty()) return;
  songs_ = songs;
  queueIds_.clear();
  for (size_t i = 0; i < songs_.size(); ++i) queueIds_.push_back(nextQueueId_++);
  order_.resize(songs_.size());
  std::iota(order_.begin(), order_.end(), 0);
  start = std::clamp(start, 0, (int)songs_.size() - 1);
  shuffle_ = shuffle;
  if (shuffle) {
    std::swap(order_[0], order_[start]);
    std::shuffle(order_.begin() + 1, order_.end(), Rng());
    pos_ = 0;
  } else {
    pos_ = start;
  }
  failures_ = 0;
  LoadCurrent(true);
}

void Player::PlayNext(const Song& song) {
  if (!Current()) { PlayList({song}, 0); return; }
  songs_.push_back(song);
  queueIds_.push_back(nextQueueId_++);
  order_.insert(order_.begin() + pos_ + 1, (int)songs_.size() - 1);
  Prefetch();
}

void Player::AddToQueue(const Song& song) {
  if (!Current()) { PlayList({song}, 0); return; }
  songs_.push_back(song);
  queueIds_.push_back(nextQueueId_++);
  order_.push_back((int)songs_.size() - 1);
  Prefetch();
}

std::vector<Player::QueueItem> Player::Queue() const {
  std::vector<QueueItem> out;
  for (int i = pos_ + 1; i < (int)order_.size(); ++i) {
    const int entry = order_[i];
    out.push_back({queueIds_[entry], songs_[entry]});
  }
  return out;
}

void Player::MoveQueued(uint64_t id, uint64_t beforeId) {
  if (id == beforeId) return;
  auto begin = order_.begin() + pos_ + 1;
  auto source = std::find_if(begin, order_.end(), [&](int i) { return queueIds_[i] == id; });
  auto target = std::find_if(begin, order_.end(), [&](int i) { return queueIds_[i] == beforeId; });
  if (source == order_.end() || (beforeId && target == order_.end())) return;
  if (source < target) std::rotate(source, source + 1, target);
  else std::rotate(target, source, source + 1);
  Prefetch();
}

void Player::RemoveQueued(uint64_t id) {
  auto begin = order_.begin() + pos_ + 1;
  auto it = std::find_if(begin, order_.end(), [&](int i) { return queueIds_[i] == id; });
  if (it == order_.end()) return;
  order_.erase(it);
  Prefetch();
}

void Player::PlayQueued(uint64_t id) {
  for (int i = pos_ + 1; i < (int)order_.size(); ++i) {
    if (queueIds_[order_[i]] == id) { JumpAhead(i - pos_); return; }
  }
}

void Player::JumpAhead(int count) {
  if (order_.empty() || count <= 0) return;
  pos_ = std::min(pos_ + count, (int)order_.size() - 1);
  LoadCurrent(true);
}

void Player::Toggle() {
  if (ShowPlaying()) { Pause(); return; }
  if (!Current()) return;
  // Pressing play on a song that couldn't be matched looks it up again.
  if (auto it = matches_.find(Current()->id); it != matches_.end() && it->second.state == Match::State::Failed) matches_.erase(it);
  if (Loaded() && state_ != "error") {
    if (state_ == "ended") Seek(0);
    ExpectPlaying();
    autoplay_ = true;
    Send("{\"cmd\":\"play\"}");
    return;
  }
  LoadCurrent(true);
}

void Player::Pause() {
  intentUntil_ = -1;
  autoplay_ = false;
  if (state_ == "playing" || state_ == "buffering") {
    time_ = DisplayTime();
    state_ = "paused";
  }
  Send("{\"cmd\":\"pause\"}");
}

void Player::Next() { Advance(false, ShowPlaying()); }

void Player::Previous() {
  if (DisplayTime() > 3 || pos_ <= 0) { Seek(0); return; }
  const bool playing = ShowPlaying();
  --pos_;
  LoadCurrent(playing);
}

void Player::Seek(double seconds) {
  if (!std::isfinite(seconds)) return;
  seconds = std::clamp(seconds, 0.0, std::max(0.0, Duration()));
  time_ = seconds;
  timeReportedAt_ = Now();
  Send("{\"cmd\":\"seek\",\"t\":" + Number(seconds) + "}");
}

void Player::SetVolume(float volume) {
  volume_ = std::clamp(volume, 0.0f, 1.0f);
  Send("{\"cmd\":\"volume\",\"v\":" + Number(volume_) + "}");
  if (muted_ && volume_ > 0) {
    muted_ = false;
    Send("{\"cmd\":\"mute\",\"on\":false}");
  }
}

void Player::ToggleMute() {
  muted_ = !muted_;
  Send(std::string("{\"cmd\":\"mute\",\"on\":") + (muted_ ? "true" : "false") + "}");
}

void Player::ToggleShuffle() {
  shuffle_ = !shuffle_;
  if (order_.empty()) return;
  if (shuffle_) {
    std::shuffle(order_.begin() + pos_ + 1, order_.end(), Rng());
  } else {
    // Back to list order, keeping the current song where it is in the list.
    const int current = order_[pos_];
    std::sort(order_.begin(), order_.end());
    pos_ = (int)(std::find(order_.begin(), order_.end(), current) - order_.begin());
  }
}

void Player::CycleRepeat() {
  repeat_ = repeat_ == "off" ? "all" : repeat_ == "all" ? "one" : "off";
}

void Player::LoadCurrent(bool autoplay) {
  const Song* s = Current();
  if (!s) return;
  if (loadedSong_) Send("{\"cmd\":\"pause\"}"); // or the last song plays on while this one is matched
  autoplay_ = autoplay;
  if (autoplay) ExpectPlaying();
  time_ = 0;
  timeReportedAt_ = Now();
  duration_ = s->durationMs / 1000.0;
  state_ = "idle";
  startedSong_ = 0;

  Match& m = matches_[s->id];
  switch (m.state) {
    case Match::State::Ready: SendLoad(*s); break;
    case Match::State::Pending: break; // OnMatch loads it
    case Match::State::Failed:
      Fail(m.failure);
      intentUntil_ = -1;
      autoplay_ = false;
      break;
    case Match::State::None: RequestMatch(*s); break;
  }
}

void Player::SendLoad(const Song& song) {
  const Match& m = matches_[song.id];
  if (!ready_ || m.next >= m.videos.size()) return; // "ready" loads it once the page is up
  loadedSong_ = song.id;
  Send("{\"cmd\":\"load\",\"videoId\":" + json::Quote(m.videos[m.next]) + ",\"autoplay\":" + (autoplay_ ? "true" : "false") + "}");
}

void Player::RequestMatch(const Song& song) {
  matches_[song.id].state = Match::State::Pending;
  const std::string url = net::ApiBase() + "/api/match?id=" + std::to_string(song.id) + "&title=" + net::UrlEncode(song.title) +
                          "&artist=" + net::UrlEncode(song.artist) + "&duration=" + std::to_string(song.durationMs / 1000);
  const int64_t id = song.id;
  net::Get(url, [this, id](net::Response& r) { OnMatch(id, r.status, r.body); });
}

void Player::OnMatch(int64_t id, int status, const std::string& body) {
  Match& m = matches_[id];
  m.videos.clear();
  m.next = 0;
  if (status == 200) {
    bool ok = false;
    const json::Value root = json::Value::Parse(body, &ok);
    for (const json::Value& c : root["candidates"].Items())
      if (std::string video = c["videoId"].Str(); !video.empty()) m.videos.push_back(std::move(video));
    if (!m.videos.empty()) m.state = Match::State::Ready;
    else { m.state = Match::State::Failed; m.failure = "Couldn't find this song on YouTube."; }
  } else {
    // Worth retrying later, so the song is not marked as failed.
    m.state = Match::State::None;
    m.failure = status == 0     ? "Couldn't reach som. Check your connection and try again."
              : status == 429   ? "Too many new songs at once. Try again in a minute."
              : status == 503   ? "Playback isn't available right now. The som service isn't set up for it yet."
                                : "Couldn't find this song right now. Try again.";
  }
  Log("match " + std::to_string(id) + " -> HTTP " + std::to_string(status) + ", " + std::to_string(m.videos.size()) + " candidates");

  const Song* s = Current();
  if (!s || s->id != id) return; // a prefetch, or the listener moved on
  if (m.state == Match::State::Ready) {
    if (autoplay_) ExpectPlaying();
    SendLoad(*s);
    return;
  }
  Fail(m.failure);
  intentUntil_ = -1;
  if (m.state == Match::State::Failed && autoplay_ && ++failures_ < (int)order_.size()) Advance(false, true);
  else autoplay_ = false;
}

void Player::Advance(bool automatic, bool autoplay) {
  if (order_.empty()) return;
  if (automatic && repeat_ == "one") {
    Seek(0);
    ExpectPlaying();
    Send("{\"cmd\":\"play\"}");
    return;
  }
  if (pos_ + 1 < (int)order_.size()) ++pos_;
  else if (repeat_ == "all") pos_ = 0;
  else {
    if (automatic) { autoplay_ = false; intentUntil_ = -1; }
    return;
  }
  LoadCurrent(autoplay);
}

void Player::Prefetch() {
  // Look up the next song while this one plays, so the skip is instant.
  if (pos_ + 1 >= (int)order_.size()) return;
  const Song& next = songs_[order_[pos_ + 1]];
  if (matches_[next.id].state == Match::State::None) RequestMatch(next);
}

void Player::Fail(const std::string& message) {
  error_ = message;
  ++errorSerial_;
}

void Player::ExpectPlaying() {
  // Keep showing "playing" through a load or skip. If playback never starts, the page's real state
  // takes over after a few seconds.
  intentUntil_ = Now() + 6.0;
}

void Player::Send(const std::string& json) {
  if (json.find("\"cmd\":\"volume\"") == std::string::npos) Log("-> " + json.substr(0, 160));
  if (host_ && ready_) host_->Send(json);
}

} // namespace som
