#include "player.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numeric>
#include <random>
#include "json.h"

namespace som {
namespace {

std::string Number(double v) {
  char text[40];
  snprintf(text, sizeof text, "%.3f", v);
  return text;
}

std::mt19937& Rng() {
  static std::mt19937 rng{std::random_device{}()};
  return rng;
}

double Length(const Song& song) { return song.durationMs / 1000.0; }

constexpr char kUnreachable[] = "Couldn't reach your music server. Check your connection, or its addresses in Settings.";
constexpr char kBlocked[] = "Windows Firewall is keeping som off your network, so it can't reach your server at home. "
                            "Allow som in Windows Security → Firewall & network protection → Allow an app through firewall.";
constexpr char kNoOutput[] = "Windows has no speakers or headphones to play through. Connect some, or choose them in Settings → System → Sound.";
constexpr char kNoMedia[] = "This edition of Windows is missing its media features. Add the Media Feature Pack in Settings → System → Optional features to play music.";

} // namespace

Player::Player(ServerIndex* library) : library_(library) {
  // Left home mid-song, say: the song carries on from the address that still answers.
  if (library_) library_->Server().onRouteLost = [self = std::weak_ptr<Player*>(self_)](const MusicServer::Route& route) {
    if (const auto player = self.lock()) (*player)->RouteLost(route);
  };
}

Player::~Player() = default;

void Player::Attach(PlayerHost* host) {
  host_ = host;
  hostReady_ = false;
  host->Attach([self = std::weak_ptr<Player*>(self_)](const std::string& json) {
    if (const auto player = self.lock()) (*player)->OnMessage(json);
  });
}

void Player::Restore(const Song& song) {
  songs_ = {song};
  queueIds_ = {nextQueueId_++};
  origins_ = {Origin::Chosen};
  order_ = {0};
  position_ = 0;
  duration_ = Length(song);
}

// --- What is going on -------------------------------------------------------------------------------

const Song* Player::Current() const {
  return position_ >= 0 && position_ < (int)order_.size() ? &songs_[order_[position_]] : nullptr;
}

Player::Origin Player::CurrentOrigin() const { return Current() ? origins_[order_[position_]] : Origin::Chosen; }

int Player::RemainingCount() const { return position_ >= 0 ? std::max(0, (int)order_.size() - position_ - 1) : 0; }

std::vector<Player::QueueItem> Player::Queue() const {
  std::vector<QueueItem> out;
  if (position_ < 0) return out;
  for (size_t i = position_ + 1; i < order_.size(); ++i) out.push_back({queueIds_[order_[i]], songs_[order_[i]], origins_[order_[i]]});
  return out;
}

std::vector<Song> Player::UpNext(size_t max) const {
  std::vector<Song> out;
  if (position_ < 0) return out;
  for (size_t i = position_ + 1; i < order_.size() && out.size() < max; ++i) out.push_back(songs_[order_[i]]);
  return out;
}

std::vector<Song> Player::ChosenSongs() const {
  std::vector<Song> out;
  for (size_t i = 0; i < songs_.size(); ++i) if (origins_[i] == Origin::Chosen) out.push_back(songs_[i]);
  return out;
}

std::vector<Song> Player::PlayedSongs() const {
  std::vector<Song> out;
  for (int i = position_ - 1; i >= 0; --i) out.push_back(songs_[order_[i]]);
  return out;
}

bool Player::Loaded() const { const Song* s = Current(); return s && loadedSong_ == s->id; }

bool Player::Matching() const {
  const Song* s = Current();
  if (!s) return false;
  const auto it = matches_.find(s->id);
  return it != matches_.end() && it->second.state == Match::State::Pending;
}

bool Player::IsPlayable(const Song& song) const { return library_ && library_->IsOnServer(song); }

bool Player::ShowPlaying() const {
  if (state_ == "playing" || state_ == "buffering") return true;
  if (autoplay_ && Matching()) return true;
  return intentUntil_ > async::Now();
}

double Player::Duration() const {
  if (duration_ > 0) return duration_;
  const Song* s = Current();
  return s ? Length(*s) : 0;
}

double Player::DisplayTime() const {
  double t = time_;
  if (state_ == "playing") t += async::Now() - timeReportedAt_;
  return std::min(std::max(t, 0.0), std::max(0.0, Duration()));
}

// --- Messages from the host -------------------------------------------------------------------------

void Player::OnMessage(const std::string& text) {
  bool ok = false;
  const json::Value message = json::Value::Parse(text, &ok);
  if (!ok) return;
  const std::string event = message["ev"].Str();
  if (event == "ready") {
    hostReady_ = true;
    Send("{\"cmd\":\"init\",\"volume\":" + Number(volume_) + ",\"muted\":" + (muted_ ? "true" : "false") + "}");
    // Load what was waiting for the host.
    if (Current() && (autoplay_ || loadedSong_ != 0 || Matching())) LoadCurrent(autoplay_);
  } else if (event == "state") {
    state_ = message["state"].Str();
    if (state_.empty()) state_ = "idle";
    if (state_ == "playing") {
      intentUntil_ = -1;
      failures_ = 0;
      retried_ = 0;
      timeReportedAt_ = async::Now();
      if (const Song* s = Current(); s && startedSong_ != s->id) {
        const Song song = *s;
        startedSong_ = song.id;
        startedEntry_ = {song, CurrentOrigin()};
        if (onSongStarted) onSongStarted(song);
        CheckRunningLow();
      }
      Prefetch();
    } else if (state_ == "paused") {
      timeReportedAt_ = async::Now();
    } else if (state_ == "ended") {
      Advance(true, true);
    }
  } else if (event == "time") {
    time_ = message["t"].Num();
    timeReportedAt_ = async::Now();
    if (const double d = message["d"].Num(); d > 0) duration_ = d;
  } else if (event == "volume") {
    volume_ = (float)message["volume"].Num(volume_);
    muted_ = message["muted"].Bool();
  } else if (event == "error") {
    StreamFailed(message["code"].Str(), message["t"].Num(time_));
  }
}

// The current song's stream wouldn't play. If the server stopped answering, the song is tried once more
// from where it got to, at the other address when there is one. A file that won't play is skipped.
void Player::StreamFailed(const std::string& code, double at) {
  const Song* current = Current();
  if (!current || loadedSong_ != current->id) return;
  if (code == "no_output" || code == "no_media") { // about this PC, not the song
    if (code == "no_media") { loadedSong_ = 0; state_ = "error"; }
    Fail(code == "no_media" ? kNoMedia : kNoOutput);
    intentUntil_ = -1;
    autoplay_ = false;
    return;
  }
  loadedSong_ = 0;
  state_ = "error";
  if (code == "library_unreachable") {
    if (library_) library_->Server().StreamFailed();
    if (retried_ != current->id) {
      retried_ = current->id;
      state_ = "idle";
      return Reload(at, autoplay_);
    }
    DropReadyMatches();
    Fail(Unreachable());
    intentUntil_ = -1;
    autoplay_ = false;
    return;
  }
  Match& match = matches_[current->id];
  match.state = Match::State::Failed;
  match.failure = "“" + current->title + "” wouldn't play from your server.";
  Skip(std::string(match.failure));
}

// The current song can't play. Says so, and moves on if music was meant to be playing, unless every song
// in the queue has failed in a row.
void Player::Skip(const std::string& message) {
  intentUntil_ = -1;
  if (autoplay_) {
    ++failures_;
    if (failures_ < (int)order_.size()) {
      Fail(message + " Skipping to the next one.");
      return Advance(false, true);
    }
  }
  Fail(message);
  autoplay_ = false;
}

// The address the current song streams from stopped answering, and another took over: the song loads
// again from there, at the same point, playing if it was.
void Player::RouteLost(const MusicServer::Route& route) {
  const Song* current = Current();
  if (!current || loadedSong_ != current->id) return;
  const auto match = matches_.find(current->id);
  if (match == matches_.end() || match->second.stream.empty() || !MusicServer::Belongs(match->second.stream, route)) return;
  const bool playing = ShowPlaying();
  loadedSong_ = 0;
  state_ = "idle";
  Reload(DisplayTime(), playing);
}

// Looks the current song up again and loads it at `seconds`, without counting it as a new start. Streams
// found so far point at an address that has stopped answering, so they are dropped.
void Player::Reload(double seconds, bool autoplay) {
  const Song* current = Current();
  if (!current) return;
  DropReadyMatches();
  resumeAt_ = std::max(0.0, seconds);
  autoplay_ = autoplay;
  if (autoplay) ExpectPlaying();
  time_ = resumeAt_;
  timeReportedAt_ = async::Now();
  RequestMatch(*current);
}

// Why the server couldn't be reached, as far as som can tell.
std::string Player::Unreachable() const { return library_ && library_->Server().LocalNetworkDenied() ? kBlocked : kUnreachable; }

std::string Player::Unplayable(const std::vector<Song>& songs) const {
  if (!library_ || !library_->Server().IsSetUp()) return "Add your music server in Settings to play music.";
  if (songs.size() == 1) return "“" + songs[0].title + "” isn't on your server yet.";
  return "None of these songs are on your server yet.";
}

// --- The queue --------------------------------------------------------------------------------------

void Player::Play(const std::vector<Song>& list, int start, bool shuffle) {
  if (list.empty()) return;
  const int requested = std::clamp(start, 0, (int)list.size() - 1);
  std::vector<Song> kept;
  int first = -1;
  for (int i = 0; i < (int)list.size(); ++i) {
    if (!IsPlayable(list[i])) continue;
    if (first < 0 && i >= requested) first = (int)kept.size();
    kept.push_back(list[i]);
  }
  if (kept.empty()) return Fail(Unplayable(list));
  first = std::max(first, 0);
  songs_ = std::move(kept);
  queueIds_.clear();
  for (size_t i = 0; i < songs_.size(); ++i) queueIds_.push_back(nextQueueId_++);
  origins_.assign(songs_.size(), Origin::Chosen);
  ++listGeneration_;
  order_.resize(songs_.size());
  std::iota(order_.begin(), order_.end(), 0);
  shuffle_ = shuffle;
  if (shuffle) {
    std::swap(order_[0], order_[first]);
    std::shuffle(order_.begin() + 1, order_.end(), Rng());
    position_ = 0;
  } else {
    position_ = first;
  }
  failures_ = 0;
  LoadCurrent(true);
}

void Player::PlayOrToggle(const std::vector<Song>& list, int index) {
  if (index < 0 || index >= (int)list.size()) return;
  if (const Song* s = Current(); s && s->id == list[index].id && Loaded()) return Toggle();
  if (!IsPlayable(list[index])) return Fail(Unplayable({list[index]}));
  Play(list, index);
}

int Player::Queue(const Song& song, Origin origin) {
  songs_.push_back(song);
  queueIds_.push_back(nextQueueId_++);
  origins_.push_back(origin);
  return (int)songs_.size() - 1;
}

void Player::PlayNext(const Song& song) {
  if (!IsPlayable(song)) return Fail(Unplayable({song}));
  if (!Current()) return Play({song}, 0);
  const int entry = Queue(song, Origin::Chosen);
  order_.insert(order_.begin() + position_ + 1, entry);
  Prefetch();
}

void Player::AddToQueue(const Song& song) {
  if (!IsPlayable(song)) return Fail(Unplayable({song}));
  if (!Current()) return Play({song}, 0);
  const int entry = Queue(song, Origin::Chosen);
  // The listener's own picks play before autoplay's.
  order_.insert(std::find_if(order_.begin() + position_ + 1, order_.end(), [&](int i) { return origins_[i] == Origin::Autoplay; }), entry);
  ResumeIfWaiting();
  Prefetch();
}

void Player::AppendAutoplay(const std::vector<Song>& list) {
  if (!Current()) return;
  bool any = false;
  for (const Song& song : list) {
    if (!IsPlayable(song)) continue;
    order_.push_back(Queue(song, Origin::Autoplay));
    any = true;
  }
  if (!any) return;
  ResumeIfWaiting();
  Prefetch();
}

void Player::RemoveQueuedAutoplay(const std::function<bool(const Song&)>& matching) {
  if (position_ < 0) return;
  order_.erase(std::remove_if(order_.begin() + std::min<size_t>(position_ + 1, order_.size()), order_.end(),
                              [&](int i) { return origins_[i] == Origin::Autoplay && (!matching || matching(songs_[i])); }), order_.end());
  Prefetch();
}

int Player::FindQueued(uint64_t id) const {
  for (int i = position_ + 1; i < (int)order_.size(); ++i) if (queueIds_[order_[i]] == id) return i;
  return -1;
}

void Player::MoveQueued(uint64_t id, uint64_t before) {
  const int source = FindQueued(id);
  if (id == before || source < 0 || (before && FindQueued(before) < 0)) return;
  const int entry = order_[source];
  order_.erase(order_.begin() + source);
  const int target = before ? FindQueued(before) : (int)order_.size();
  order_.insert(order_.begin() + target, entry);
  Prefetch();
}

void Player::RemoveQueued(uint64_t id) {
  const int index = FindQueued(id);
  if (index < 0) return;
  order_.erase(order_.begin() + index);
  Prefetch();
  CheckRunningLow();
}

void Player::PlayQueued(uint64_t id) {
  if (const int index = FindQueued(id); index >= 0) JumpAhead(index - position_);
}

void Player::JumpAhead(int count) {
  if (order_.empty() || count <= 0) return;
  position_ = std::min(position_ + count, (int)order_.size() - 1);
  LoadCurrent(true);
}

// --- Transport --------------------------------------------------------------------------------------

void Player::Toggle() {
  if (ShowPlaying()) return Pause();
  const Song* current = Current();
  if (!current) return;
  if (const auto it = matches_.find(current->id); it != matches_.end() && it->second.state == Match::State::Failed) matches_.erase(it);
  if (Loaded() && state_ != "error") {
    if (state_ == "ended") Seek(0);
    ExpectPlaying();
    autoplay_ = true;
    return Send(R"({"cmd":"play"})");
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
  Send(R"({"cmd":"pause"})");
}

void Player::Previous() {
  if (DisplayTime() > 3 || position_ <= 0) return Seek(0);
  const bool playing = ShowPlaying();
  --position_;
  LoadCurrent(playing);
}

void Player::Seek(double seconds) {
  if (!std::isfinite(seconds)) return;
  seconds = std::min(std::max(0.0, seconds), Duration());
  time_ = seconds;
  timeReportedAt_ = async::Now();
  Send("{\"cmd\":\"seek\",\"t\":" + Number(seconds) + "}");
}

void Player::SetVolume(float volume) {
  volume_ = std::clamp(volume, 0.0f, 1.0f);
  const float wanted = volume_;
  Send("{\"cmd\":\"volume\",\"v\":" + Number(volume_) + "}");
  if (muted_ && volume_ > 0) {
    muted_ = false;
    Send(R"({"cmd":"mute","on":false})");
  }
  if (onVolume) onVolume(wanted);
}

void Player::ToggleMute() {
  muted_ = !muted_;
  Send(std::string("{\"cmd\":\"mute\",\"on\":") + (muted_ ? "true" : "false") + "}");
}

void Player::ToggleShuffle() {
  shuffle_ = !shuffle_;
  if (order_.empty() || position_ < 0) return;
  if (shuffle_) {
    std::shuffle(order_.begin() + position_ + 1, order_.end(), Rng());
  } else {
    // Back to list order, keeping the current song where it is in the list.
    const int current = order_[position_];
    std::sort(order_.begin(), order_.end());
    position_ = (int)(std::find(order_.begin(), order_.end(), current) - order_.begin());
  }
}

void Player::CycleRepeat() {
  repeat_ = repeat_ == RepeatMode::Off ? RepeatMode::All : repeat_ == RepeatMode::All ? RepeatMode::One : RepeatMode::Off;
}

// --- Loading and looking up -------------------------------------------------------------------------

void Player::LoadCurrent(bool autoplay) {
  if (!Current()) return;
  const Song song = *Current();
  // Trying the same song again (its stream stopped answering) isn't leaving it.
  if (!startedEntry_ || startedEntry_->first.id != song.id) ReportLeaving();
  waitingForMore_ = false;
  if (loadedSong_ != 0) Send(R"({"cmd":"pause"})");
  resumeAt_ = 0;
  autoplay_ = autoplay;
  if (autoplay) ExpectPlaying();
  time_ = 0;
  timeReportedAt_ = async::Now();
  duration_ = Length(song);
  state_ = "idle";
  startedSong_ = 0;
  DropIfStale(song);

  const auto it = matches_.find(song.id);
  switch (it == matches_.end() ? Match::State::None : it->second.state) {
    case Match::State::Ready: return SendLoad(song);
    case Match::State::Pending: return; // OnLookup loads it
    case Match::State::Failed:
      Fail(std::string(it->second.failure));
      intentUntil_ = -1;
      autoplay_ = false;
      return;
    case Match::State::None: return RequestMatch(song);
  }
}

// Hand the song's stream to the host, once the host is ready.
void Player::SendLoad(const Song& song) {
  const auto it = matches_.find(song.id);
  if (it == matches_.end() || it->second.state != Match::State::Ready || it->second.stream.empty() || !hostReady_) return;
  loadedSong_ = song.id;
  const std::string start = resumeAt_ > 0 ? ",\"t\":" + Number(resumeAt_) : "";
  resumeAt_ = 0;
  Send("{\"cmd\":\"load\",\"url\":" + json::Quote(it->second.stream) + ",\"autoplay\":" + (autoplay_ ? "true" : "false") + start + "}");
}

void Player::RequestMatch(const Song& song) {
  Match& match = matches_[song.id];
  match.state = Match::State::Pending;
  match.basis = CurrentBasis();
  Look(self_, library_, song);
}

Task<void> Player::Look(std::weak_ptr<Player*> self, ServerIndex* library, Song song) {
  co_await async::NextTurn();
  if (self.expired()) co_return;
  MusicServer::Resolution resolution;
  if (library) resolution = co_await library->StreamFor(song);
  if (const auto player = self.lock()) (*player)->OnLookup(song, resolution);
}

void Player::OnLookup(const Song& song, const MusicServer::Resolution& resolution) {
  using Kind = MusicServer::Resolution::Kind;
  Match& match = matches_[song.id];
  switch (resolution.kind) {
    case Kind::Match:
      match.state = Match::State::Ready;
      match.stream = resolution.url;
      match.failure.clear();
      break;
    case Kind::NoMatch:
      match.state = Match::State::Failed;
      match.stream.clear();
      match.failure = library_ && library_->Server().IsSetUp() ? "“" + song.title + "” isn't on your server." : Unplayable({song});
      break;
    case Kind::ServerError:
      // Worth trying again later, so the song is not marked as failed.
      match.state = Match::State::None;
      match.stream.clear();
      match.failure = Unreachable();
      break;
  }
  const Song* current = Current();
  if (!current || current->id != song.id) return; // a prefetch, or the listener moved on
  if (match.state == Match::State::Ready) {
    if (autoplay_) ExpectPlaying();
    SendLoad(song);
  } else if (match.state == Match::State::Failed) {
    Skip(std::string(match.failure));
  } else {
    Fail(match.failure);
    intentUntil_ = -1;
    autoplay_ = false;
  }
}

void Player::Advance(bool automatic, bool autoplay) {
  if (order_.empty()) return;
  if (automatic && repeat_ == RepeatMode::One) {
    Seek(0);
    ExpectPlaying();
    return Send(R"({"cmd":"play"})");
  }
  if (position_ + 1 < (int)order_.size()) {
    ++position_;
  } else if (repeat_ == RepeatMode::All) {
    position_ = 0;
  } else {
    if (automatic) {
      autoplay_ = false;
      intentUntil_ = -1;
      ReportLeaving();
      waitingForMore_ = true;
      // Autoplay should have filled the queue by now; ask again in case it couldn't.
      CheckRunningLow();
    }
    return;
  }
  LoadCurrent(autoplay);
}

// Tells onSongLeft how much of the song that was playing got heard.
void Player::ReportLeaving() {
  if (!startedEntry_) return;
  const auto [song, origin] = *std::exchange(startedEntry_, std::nullopt);
  const bool finished = state_ == "ended";
  const double length = Duration();
  if (onSongLeft) onSongLeft({song, origin, finished ? length : DisplayTime(), length, finished});
}

void Player::CheckRunningLow() {
  if (repeat_ == RepeatMode::Off && Current() && RemainingCount() <= kRefillThreshold && onRunningLow) onRunningLow();
}

// The queue had run out when new songs arrived: carry on with the first of them.
void Player::ResumeIfWaiting() {
  if (!waitingForMore_ || position_ + 1 >= (int)order_.size()) return;
  waitingForMore_ = false;
  ++position_;
  LoadCurrent(true);
}

// Look up the next song while this one plays, so the skip is instant.
void Player::Prefetch() {
  if (position_ + 1 >= (int)order_.size()) return;
  const Song next = songs_[order_[position_ + 1]];
  DropIfStale(next);
  const auto it = matches_.find(next.id);
  if (it == matches_.end() || it->second.state == Match::State::None) RequestMatch(next);
}

Player::Basis Player::CurrentBasis() const { return library_ ? Basis{library_->Server().Generation(), library_->Revision()} : Basis{}; }

// A song looked up before the music server's settings, its address or its list of songs changed is looked
// up again the next time it loads. One that is already playing carries on where it is.
void Player::DropIfStale(const Song& song) {
  const auto it = matches_.find(song.id);
  if (it != matches_.end() && (it->second.state == Match::State::Ready || it->second.state == Match::State::Failed) && it->second.basis != CurrentBasis())
    matches_.erase(it);
}

void Player::DropReadyMatches() {
  std::erase_if(matches_, [](const auto& item) { return item.second.state == Match::State::Ready; });
}

void Player::Fail(const std::string& message) {
  error_ = message;
  ++errorSerial_;
}

// Keep showing "playing" through a load or skip. If playback never starts, the host's real state takes
// over after a few seconds.
void Player::ExpectPlaying() { intentUntil_ = async::Now() + 6; }

void Player::Send(const std::string& json) { if (hostReady_ && host_) host_->Send(json); }

} // namespace som
