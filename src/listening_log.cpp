#include "listening_log.h"
#include <algorithm>
#include <unordered_set>
#include "dates.h"
#include "files.h"
#include "json.h"

namespace som {

using json::Value;
using Outcome = ListenEvent::Outcome;
using Origin = Player::Origin;

// --- What was played --------------------------------------------------------------------------------

ListeningLog::ListeningLog(std::wstring path, std::function<double()> now) : path_(std::move(path)), now_(now ? std::move(now) : dates::Now) {
  const auto data = path_.empty() ? std::nullopt : files::Read(path_);
  if (!data) return;
  const Value root = Value::Parse(*data);
  for (const Value& v : root["events"].Items()) {
    const std::string outcome = v["outcome"].Str(), origin = v["origin"].Str();
    ListenEvent e{v["songId"].Int(), v["artistId"].Int(), v["genre"].Str(), v["at"].Num(), v["listened"].Num()};
    if (!e.songId || !v["at"].IsNumber()) continue;
    if (outcome == "skipped") e.outcome = Outcome::Skipped;
    else if (outcome == "completed") e.outcome = Outcome::Completed;
    else if (outcome != "partial") continue;
    if (origin == "autoplay") e.origin = Origin::Autoplay;
    else if (origin != "chosen") continue;
    events_.push_back(std::move(e));
  }
}

void ListeningLog::Record(const Player::Played& played) {
  if (!played.song.id) return;
  events_.push_back({played.song.id, played.song.artistId, played.song.genre, now_(), played.listened,
                     OutcomeOf(played.listened, played.duration, played.finished), played.origin});
  if (events_.size() > kLimit) events_.erase(events_.begin(), events_.end() - kLimit);
  Save();
}

void ListeningLog::Clear() {
  events_.clear();
  Save();
}

std::vector<int64_t> ListeningLog::RecentSongIds(size_t count) const {
  std::unordered_set<int64_t> seen;
  std::vector<int64_t> ids;
  for (auto it = events_.rbegin(); it != events_.rend() && ids.size() < count; ++it) if (seen.insert(it->songId).second) ids.push_back(it->songId);
  return ids;
}

std::optional<Outcome> ListeningLog::LastOutcome(int64_t songId) const {
  const auto it = std::find_if(events_.rbegin(), events_.rend(), [&](const ListenEvent& e) { return e.songId == songId; });
  return it == events_.rend() ? std::nullopt : std::optional(it->outcome);
}

Outcome ListeningLog::OutcomeOf(double listened, double duration, bool finished) {
  if (finished || (duration > 0 && listened >= duration * kCompleteAt)) return Outcome::Completed;
  return listened < kSkipBefore ? Outcome::Skipped : Outcome::Partial;
}

std::vector<std::vector<ListenEvent>> ListeningLog::Sessions(const std::vector<ListenEvent>& events, double gap) {
  std::vector<std::vector<ListenEvent>> sessions;
  for (const ListenEvent& event : events) {
    if (sessions.empty() || event.at - sessions.back().back().at > gap) sessions.emplace_back();
    sessions.back().push_back(event);
  }
  return sessions;
}

void ListeningLog::Save() const {
  if (path_.empty()) return;
  Value list = Value::Array();
  for (const ListenEvent& e : events_) {
    list.Push(Value::Object().Set("songId", e.songId).Set("artistId", e.artistId).Set("genre", e.genre).Set("at", e.at).Set("listened", e.listened)
                  .Set("outcome", e.outcome == Outcome::Skipped ? "skipped" : e.outcome == Outcome::Completed ? "completed" : "partial")
                  .Set("origin", e.origin == Origin::Autoplay ? "autoplay" : "chosen"));
  }
  files::Write(path_, json::Write(Value::Object().Set("version", 1).Set("events", std::move(list))));
}

// --- Not interested ---------------------------------------------------------------------------------

namespace {

std::vector<Blocklist::Entry> ReadEntries(const Value& list) {
  std::vector<Blocklist::Entry> out;
  for (const Value& v : list.Items()) if (const int64_t id = v["id"].Int()) out.push_back({id, v["name"].Str()});
  return out;
}

Value EntriesValue(const std::vector<Blocklist::Entry>& entries) {
  Value list = Value::Array();
  for (const auto& e : entries) list.Push(Value::Object().Set("id", e.id).Set("name", e.name));
  return list;
}

} // namespace

Blocklist::Blocklist(std::wstring path) : path_(std::move(path)) {
  const auto data = path_.empty() ? std::nullopt : files::Read(path_);
  if (!data) return;
  const Value root = Value::Parse(*data);
  songs_ = ReadEntries(root["songs"]);
  artists_ = ReadEntries(root["artists"]);
  Index();
}

bool Blocklist::Blocks(const Song& song) const { return songIds_.contains(song.id) || (song.artistId && artistIds_.contains(song.artistId)); }

void Blocklist::HideSong(const Song& song) {
  if (!song.id || songIds_.contains(song.id)) return;
  songs_.push_back({song.id, song.title + " \xC2\xB7 " + song.artist});
  Changed();
}

void Blocklist::HideArtistOf(const Song& song) {
  if (!song.artistId || artistIds_.contains(song.artistId)) return;
  artists_.push_back({song.artistId, song.artist});
  Changed();
}

void Blocklist::UnhideSong(int64_t id) {
  std::erase_if(songs_, [id](const Entry& e) { return e.id == id; });
  Changed();
}

void Blocklist::UnhideArtist(int64_t id) {
  std::erase_if(artists_, [id](const Entry& e) { return e.id == id; });
  Changed();
}

void Blocklist::Clear() {
  songs_.clear();
  artists_.clear();
  Changed();
}

void Blocklist::Index() {
  songIds_.clear();
  artistIds_.clear();
  for (const Entry& e : songs_) songIds_.insert(e.id);
  for (const Entry& e : artists_) artistIds_.insert(e.id);
}

void Blocklist::Changed() {
  Index();
  if (!path_.empty()) files::Write(path_, json::Write(Value::Object().Set("version", 1).Set("songs", EntriesValue(songs_)).Set("artists", EntriesValue(artists_))));
}

} // namespace som
