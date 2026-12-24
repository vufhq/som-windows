#include "playlist_store.h"
#include <algorithm>
#include <cmath>
#include <map>
#include "dates.h"
#include "files.h"
#include "json.h"

namespace som {
namespace {

using json::Value;
using Kind = PlaylistSyncError::Kind;

constexpr double kFirstRetry = 5, kLongestRetry = 120;

// The Mac's file: Swift writes a change as one member named after it, holding its values.
Value EntryValue(const PlaylistEntry& e) {
  Value v = Value::Object();
  v.Set("id", e.id.Str()).Set("position", e.position).Set("song", SongValue(e.song)).Set("addedAt", e.addedAt);
  return v;
}
Value EntriesValue(const std::vector<PlaylistEntry>& entries) {
  Value list = Value::Array();
  for (const auto& e : entries) list.Push(EntryValue(e));
  return list;
}
Value PlaylistValue(const Playlist& p) {
  Value v = Value::Object();
  v.Set("id", p.id.Str()).Set("name", p.name).Set("description", p.description).Set("createdAt", p.createdAt).Set("updatedAt", p.updatedAt).Set("entries", EntriesValue(p.entries));
  return v;
}
Value ChangeValue(const PlaylistChange& change) {
  Value in = Value::Object();
  const char* name = "";
  if (const auto* c = std::get_if<PlaylistChange::Create>(&change.what)) {
    name = "create";
    in.Set("id", c->id.Str()).Set("name", c->name).Set("description", c->description).Set("at", c->at);
  } else if (const auto* r = std::get_if<PlaylistChange::Rename>(&change.what)) {
    name = "rename";
    in.Set("id", r->id.Str()).Set("name", r->name).Set("description", r->description);
  } else if (const auto* d = std::get_if<PlaylistChange::Delete>(&change.what)) {
    name = "delete";
    in.Set("id", d->id.Str());
  } else if (const auto* a = std::get_if<PlaylistChange::Add>(&change.what)) {
    name = "add";
    in.Set("playlist", a->playlist.Str()).Set("entries", EntriesValue(a->entries));
  } else if (const auto* m = std::get_if<PlaylistChange::Remove>(&change.what)) {
    name = "remove";
    Value ids = Value::Array();
    for (const Uuid& id : m->entries) ids.Push(id.Str());
    in.Set("playlist", m->playlist.Str()).Set("entries", ids);
  } else if (const auto* o = std::get_if<PlaylistChange::Move>(&change.what)) {
    name = "move";
    in.Set("playlist", o->playlist.Str()).Set("entry", o->entry.Str()).Set("position", o->position);
  }
  return Value::Object().Set(name, in);
}

std::vector<PlaylistEntry> ReadEntries(const Value& list) {
  std::vector<PlaylistEntry> out;
  for (const Value& v : list.Items()) {
    PlaylistEntry e;
    const auto id = Uuid::Parse(v["id"].Str());
    if (!id || !v["position"].IsNumber() || !ParseSong(v["song"], e.song)) continue;
    e.id = *id;
    e.position = v["position"].Num();
    e.addedAt = v["addedAt"].Num();
    out.push_back(std::move(e));
  }
  return out;
}
std::optional<Playlist> ReadPlaylist(const Value& v) {
  const auto id = Uuid::Parse(v["id"].Str());
  if (!id || !v["name"].IsString()) return std::nullopt;
  return Playlist{*id, v["name"].Str(), v["description"].Str(), v["createdAt"].Num(), v["updatedAt"].Num(), ReadEntries(v["entries"])};
}
std::optional<PlaylistChange> ReadChange(const Value& v) {
  if (v.Members().size() != 1) return std::nullopt;
  const auto& [name, in] = v.Members().front();
  const auto id = Uuid::Parse(in["id"].Str()), playlist = Uuid::Parse(in["playlist"].Str());
  if (name == "create" && id) return PlaylistChange{PlaylistChange::Create{*id, in["name"].Str(), in["description"].Str(), in["at"].Num()}};
  if (name == "rename" && id) return PlaylistChange{PlaylistChange::Rename{*id, in["name"].Str(), in["description"].Str()}};
  if (name == "delete" && id) return PlaylistChange{PlaylistChange::Delete{*id}};
  if (name == "add" && playlist) return PlaylistChange{PlaylistChange::Add{*playlist, ReadEntries(in["entries"])}};
  if (name == "remove" && playlist) {
    PlaylistChange::Remove remove{*playlist, {}};
    for (const Value& entry : in["entries"].Items()) if (const auto e = Uuid::Parse(entry.Str())) remove.entries.push_back(*e);
    return PlaylistChange{remove};
  }
  if (name == "move" && playlist)
    if (const auto entry = Uuid::Parse(in["entry"].Str()); entry && in["position"].IsNumber()) return PlaylistChange{PlaylistChange::Move{*playlist, *entry, in["position"].Num()}};
  return std::nullopt;
}

void Sort(std::vector<Playlist>& playlists) {
  std::stable_sort(playlists.begin(), playlists.end(), [](const Playlist& a, const Playlist& b) { return a.updatedAt != b.updatedAt ? a.updatedAt > b.updatedAt : a.createdAt > b.createdAt; });
}

} // namespace

PlaylistStore::PlaylistStore(std::function<double()> now, std::function<Task<bool>(double)> sleep)
    : now_(now ? std::move(now) : dates::Now), sleep_(sleep ? std::move(sleep) : [](double seconds) -> Task<bool> { co_await async::Sleep(seconds); co_return true; }) {}

// --- The account ------------------------------------------------------------------------------------

void PlaylistStore::Open(std::shared_ptr<PlaylistRemote> remote, std::wstring path) {
  Close();
  remote_ = std::move(remote);
  path_ = std::move(path);
  open_ = true;
  Load();
  async::Spawn([this, alive = std::weak_ptr<int>(alive_), generation = generation_]() -> Task<void> {
    if (!alive.expired() && generation == generation_) co_await Refresh();
  });
}

void PlaylistStore::Close() {
  ++generation_;
  flush_ = {};
  fetching_ = retrying_ = loaded_ = open_ = false;
  remote_.reset();
  path_.clear();
  playlists_.clear();
  ++revision_;
  pending_.clear();
  SetSync(Sync::Idle);
  retryDelay_ = kFirstRetry;
}

const Playlist* PlaylistStore::Find(const Uuid& id) const {
  const auto it = std::find_if(playlists_.begin(), playlists_.end(), [&](const Playlist& p) { return p.id == id; });
  return it == playlists_.end() ? nullptr : &*it;
}

// --- Editing ----------------------------------------------------------------------------------------

std::optional<Uuid> PlaylistStore::Create(const std::string& rawName, const std::string& description, const std::vector<Song>& songs) {
  const auto name = Playlist::CleanName(rawName);
  if (!open_ || !name) return std::nullopt;
  const Uuid id = Uuid::New();
  Record({PlaylistChange::Create{id, *name, Playlist::CleanDescription(description), now_()}});
  if (!songs.empty()) Add(songs, id);
  return id;
}

void PlaylistStore::Rename(const Uuid& id, const std::string& rawName, const std::string& rawDescription) {
  const Playlist* playlist = Find(id);
  const auto name = Playlist::CleanName(rawName);
  if (!playlist || !name) return;
  const std::string description = Playlist::CleanDescription(rawDescription);
  if (*name == playlist->name && description == playlist->description) return;
  Record({PlaylistChange::Rename{Uuid(id), *name, description}});
}

void PlaylistStore::Delete(const Uuid& id) { if (Find(id)) Record({PlaylistChange::Delete{Uuid(id)}}); }

int PlaylistStore::Add(const std::vector<Song>& songs, const Uuid& id) {
  const Playlist* playlist = Find(id);
  if (!playlist) return 0;
  std::unordered_set<int64_t> seen;
  for (const auto& e : playlist->entries) seen.insert(e.song.id);
  std::vector<Song> fresh;
  for (const Song& s : songs) if (s.id != 0 && seen.insert(s.id).second) fresh.push_back(s);
  if (fresh.empty()) return 0;
  const auto positions = playlist_order::Appending(fresh.size(), playlist->entries);
  const double at = now_();
  std::vector<PlaylistEntry> entries;
  for (size_t i = 0; i < fresh.size(); ++i) entries.push_back({Uuid::New(), positions[i], std::move(fresh[i]), at});
  const int count = (int)entries.size();
  Record({PlaylistChange::Add{Uuid(id), std::move(entries)}});
  return count;
}

void PlaylistStore::Remove(const std::vector<Uuid>& entries, const Uuid& id) {
  const Playlist* playlist = Find(id);
  if (!playlist) return;
  std::vector<Uuid> gone;
  for (const Uuid& entry : entries)
    if (std::any_of(playlist->entries.begin(), playlist->entries.end(), [&](const PlaylistEntry& e) { return e.id == entry; })) gone.push_back(entry);
  if (!gone.empty()) Record({PlaylistChange::Remove{Uuid(id), std::move(gone)}});
}

void PlaylistStore::Move(const Uuid& id, const std::vector<int>& source, int destination, const std::unordered_set<Uuid>* shown) {
  const Playlist* playlist = Find(id);
  if (!playlist) return;
  const Uuid list = id;
  std::vector<PlaylistEntry> entries;
  for (const auto& e : playlist->entries) if (!shown || shown->contains(e.id)) entries.push_back(e);
  for (const auto& move : playlist_order::Moves(entries, source, destination)) Record({PlaylistChange::Move{list, move.id, move.position}});
}

// --- Syncing ----------------------------------------------------------------------------------------

Task<void> PlaylistStore::Refresh() {
  const auto remote = remote_;
  if (!remote || fetching_) co_return;
  const int generation = generation_;
  const auto stale = [this, alive = std::weak_ptr<int>(alive_), generation] { return alive.expired() || generation != generation_; };
  // Holds back new send loops until the read is in, so an edit can't be confirmed by the server after the
  // read started and then vanish from what the read returns.
  fetching_ = true;
  SetSync(Sync::Syncing);
  if (const auto flush = flush_) co_await flush;
  if (stale()) co_return;
  const bool sent = co_await Drain(generation);
  if (stale()) co_return;
  if (!sent) { fetching_ = false; loaded_ = true; co_return; }
  auto answer = co_await remote->Fetch();
  if (stale()) co_return;
  loaded_ = true;
  if (answer) {
    std::vector<Playlist> merged = std::move(answer.Value());
    for (const auto& change : pending_) change.Apply(merged, now_());
    Sort(merged);
    playlists_ = std::move(merged);
    ++revision_;
    Save();
    SetSync(Sync::Idle);
    retryDelay_ = kFirstRetry;
  } else {
    Settle(answer.Error());
  }
  fetching_ = false;
  ScheduleFlush(); // edits made while reading waited for it
}

void PlaylistStore::Record(PlaylistChange change) {
  change.Apply(playlists_, now_());
  ++revision_;
  Sort(playlists_);
  pending_.push_back(std::move(change));
  Save();
  ScheduleFlush();
}

// Starts the one send loop, unless it is running already or a read is in progress (the read sends first
// itself).
void PlaylistStore::ScheduleFlush() {
  if (flush_ || fetching_ || !remote_ || pending_.empty()) return;
  flush_ = async::Spawn([this, alive = std::weak_ptr<int>(alive_), generation = generation_]() -> Task<void> {
    if (alive.expired()) co_return;
    const bool sent = co_await Drain(generation);
    if (alive.expired() || generation != generation_) co_return;
    if (sent && !fetching_) SetSync(Sync::Idle);
    flush_ = {};
  });
}

// Sends edits one at a time, oldest first, stopping at the first that has to wait. True when nothing is
// left to send.
Task<bool> PlaylistStore::Drain(int generation) {
  const auto stale = [this, alive = std::weak_ptr<int>(alive_), generation] { return alive.expired() || generation != generation_; };
  while (!stale() && remote_ && !pending_.empty()) {
    const auto remote = remote_;
    const auto answer = co_await remote->Send(pending_.front());
    if (stale()) co_return false;
    // An edit that can never succeed is dropped, and the next read shows the server's truth.
    if (!answer && answer.Error().kind != Kind::Rejected) { Settle(answer.Error()); co_return false; }
    pending_.erase(pending_.begin());
    Save();
  }
  co_return !stale();
}

void PlaylistStore::Settle(const PlaylistSyncError& error) {
  switch (error.kind) {
    case Kind::Offline: SetSync(Sync::Offline); return ScheduleRetry();
    case Kind::Unauthorized: return SetSync(Sync::Failed, "Sign in again to sync your playlists.");
    case Kind::Unavailable: case Kind::Rejected: SetSync(Sync::Failed, "Playlists couldn't sync. som will try again."); return ScheduleRetry();
  }
}

// Tries again after 5 s, doubling up to 2 minutes, for as long as the account is open.
void PlaylistStore::ScheduleRetry() {
  if (std::exchange(retrying_, true)) return;
  const double delay = retryDelay_;
  retryDelay_ = std::min(retryDelay_ * 2, kLongestRetry);
  async::Spawn([this, alive = std::weak_ptr<int>(alive_), generation = generation_, delay, sleep = sleep_]() -> Task<void> {
    const bool slept = co_await sleep(delay);
    if (!slept || alive.expired() || generation != generation_) co_return;
    retrying_ = false;
    co_await Refresh();
  });
}

// --- The file ---------------------------------------------------------------------------------------

void PlaylistStore::Save() const {
  if (path_.empty()) return;
  Value playlists = Value::Array(), pending = Value::Array();
  for (const auto& p : playlists_) playlists.Push(PlaylistValue(p));
  for (const auto& c : pending_) pending.Push(ChangeValue(c));
  if (const size_t slash = path_.rfind(L'\\'); slash != path_.npos) files::MakeFolder(path_.substr(0, slash));
  files::Write(path_, json::Write(Value::Object().Set("version", 1).Set("playlists", playlists).Set("pending", pending)));
}

void PlaylistStore::Load() {
  const auto data = path_.empty() ? std::nullopt : files::Read(path_);
  if (!data) return;
  const Value root = Value::Parse(*data);
  if (!root["playlists"].IsArray() || !root["pending"].IsArray()) return;
  for (const Value& v : root["playlists"].Items()) if (auto p = ReadPlaylist(v)) playlists_.push_back(std::move(*p));
  ++revision_;
  for (const Value& v : root["pending"].Items()) if (auto c = ReadChange(v)) pending_.push_back(std::move(*c));
  Sort(playlists_);
  loaded_ = true;
}

// --- Supabase ---------------------------------------------------------------------------------------

Task<Result<std::vector<Playlist>, PlaylistSyncError>> SupabasePlaylists::Fetch() {
  const std::string base = base_;
  const SendRequest send = send_;
  const auto lists = co_await Perform(send, ListRequest(base));
  if (!lists) co_return lists.Error();
  bool ok = false;
  const Value rows = Value::Parse(lists.Value(), &ok);
  if (!ok || !rows.IsArray()) co_return PlaylistSyncError{Kind::Unavailable, 200};
  std::map<Uuid, std::vector<PlaylistEntry>> entries;
  for (int offset = 0;;) {
    const auto page = co_await Perform(send, EntriesRequest(base, offset));
    if (!page) co_return page.Error();
    const Value found = Value::Parse(page.Value(), &ok);
    if (!ok || !found.IsArray()) co_return PlaylistSyncError{Kind::Unavailable, 200};
    for (const Value& row : found.Items()) { // a bad entry never hides a playlist
      PlaylistEntry e;
      const auto id = Uuid::Parse(row["id"].Str()), list = Uuid::Parse(row["playlist_id"].Str());
      if (!id || !list || !row["position"].IsNumber() || !row["added_at"].IsString() || !ParseSong(row["song"], e.song)) continue;
      e.id = *id;
      e.position = row["position"].Num();
      e.addedAt = ParsePostgresTime(row["added_at"].Str()).value_or(dates::kDistantPast);
      entries[*list].push_back(std::move(e));
    }
    const int count = (int)found.Items().size();
    if (count != kPageSize) break;
    offset += count;
  }
  std::vector<Playlist> out;
  for (const Value& row : rows.Items()) {
    const auto id = Uuid::Parse(row["id"].Str());
    if (!id || !row["name"].IsString() || !row["created_at"].IsString() || !row["updated_at"].IsString()) co_return PlaylistSyncError{Kind::Unavailable, 200};
    Playlist p{*id, row["name"].Str(), row["description"].Str(), ParsePostgresTime(row["created_at"].Str()).value_or(dates::kDistantPast),
               ParsePostgresTime(row["updated_at"].Str()).value_or(dates::kDistantPast), std::move(entries[*id])};
    std::stable_sort(p.entries.begin(), p.entries.end(), playlist_order::InOrder);
    out.push_back(std::move(p));
  }
  co_return out;
}

Task<Result<void, PlaylistSyncError>> SupabasePlaylists::Send(PlaylistChange change) {
  const auto answer = co_await Perform(send_, RequestFor(change, base_));
  if (!answer) co_return answer.Error();
  co_return Result<void, PlaylistSyncError>();
}

Task<Result<std::string, PlaylistSyncError>> SupabasePlaylists::Perform(SendRequest send, net::Request request) {
  const auto answer = co_await send(std::move(request));
  if (!answer) {
    const auto kind = answer.Error().kind;
    co_return PlaylistSyncError{kind == AccountError::Kind::Offline ? Kind::Offline
                                : kind == AccountError::Kind::SessionEnded || kind == AccountError::Kind::NotConfigured ? Kind::Unauthorized : Kind::Unavailable, 0};
  }
  if (const auto error = Check(answer.Value().status)) co_return *error;
  co_return answer.Value().body;
}

std::optional<PlaylistSyncError> SupabasePlaylists::Check(int status) {
  if (status >= 200 && status < 300) return std::nullopt;
  if (status == 401) return PlaylistSyncError{Kind::Unauthorized, status};
  if (status == 408 || status == 425 || status == 429 || status >= 500) return PlaylistSyncError{Kind::Unavailable, status};
  return PlaylistSyncError{Kind::Rejected, status};
}

net::Request SupabasePlaylists::ListRequest(const std::string& base) {
  net::Request request;
  request.url = base + "/rest/v1/playlists?select=id,name,description,created_at,updated_at&order=updated_at.desc";
  return request;
}

net::Request SupabasePlaylists::EntriesRequest(const std::string& base, int offset) {
  net::Request request;
  request.url = base + "/rest/v1/playlist_tracks?select=id,playlist_id,position,song,added_at&order=playlist_id.asc,position.asc,id.asc&limit=" +
                std::to_string(kPageSize) + "&offset=" + std::to_string(offset);
  return request;
}

net::Request SupabasePlaylists::RequestFor(const PlaylistChange& change, const std::string& base) {
  const auto write = [&](const char* method, const std::string& path, bool insert, const Value& body) {
    net::Request request;
    request.url = base + "/rest/v1/" + path;
    request.method = method;
    // A retried insert of something the server already has is ignored rather than refused.
    request.headers = {{"Prefer", insert ? "resolution=ignore-duplicates,return=minimal" : "return=minimal"}};
    if (!body.IsNull()) {
      request.headers.emplace_back("Content-Type", "application/json");
      request.body = json::Write(body, {false, true});
    }
    return request;
  };
  if (const auto* c = std::get_if<PlaylistChange::Create>(&change.what)) {
    Value row = Value::Object();
    row.Set("id", c->id.Lower()).Set("name", c->name).Set("description", c->description);
    return write("POST", "playlists?on_conflict=id", true, Value::Array().Push(row));
  }
  if (const auto* r = std::get_if<PlaylistChange::Rename>(&change.what))
    return write("PATCH", "playlists?id=eq." + r->id.Lower(), false, Value::Object().Set("name", r->name).Set("description", r->description));
  if (const auto* d = std::get_if<PlaylistChange::Delete>(&change.what)) return write("DELETE", "playlists?id=eq." + d->id.Lower(), false, {});
  if (const auto* a = std::get_if<PlaylistChange::Add>(&change.what)) {
    Value rows = Value::Array();
    for (const auto& e : a->entries)
      rows.Push(Value::Object().Set("id", e.id.Lower()).Set("playlist_id", a->playlist.Lower()).Set("position", e.position).Set("song", SongValue(e.song)));
    return write("POST", "playlist_tracks?on_conflict=id", true, rows);
  }
  if (const auto* m = std::get_if<PlaylistChange::Remove>(&change.what)) {
    std::string ids;
    for (const Uuid& id : m->entries) ids += (ids.empty() ? "" : ",") + id.Lower();
    return write("DELETE", "playlist_tracks?id=in.(" + ids + ")", false, {});
  }
  const auto& o = std::get<PlaylistChange::Move>(change.what);
  return write("PATCH", "playlist_tracks?id=eq." + o.entry.Lower(), false, Value::Object().Set("position", o.position));
}

std::optional<Date> ParsePostgresTime(std::string text) {
  if (text.size() > 10 && text[10] == ' ') text[10] = 'T';
  const auto number = [&](size_t at, size_t digits) {
    int n = 0;
    for (size_t i = at; i < at + digits; ++i) {
      if (i >= text.size() || text[i] < '0' || text[i] > '9') return -1;
      n = n * 10 + (text[i] - '0');
    }
    return n;
  };
  const int year = number(0, 4), month = number(5, 2), day = number(8, 2), hour = number(11, 2), minute = number(14, 2), second = number(17, 2);
  if (text.size() < 20 || text[4] != '-' || text[7] != '-' || text[10] != 'T' || text[13] != ':' || text[16] != ':' || year < 0 || month < 1 || month > 12 ||
      day < 1 || day > 31 || hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 60) return std::nullopt;
  size_t at = 19;
  int thousandths = 0;
  if (text[at] == '.') { // as the Mac: no finer than a thousandth
    int digits = 0;
    for (++at; at < text.size() && text[at] >= '0' && text[at] <= '9'; ++at, ++digits) if (digits < 3) thousandths = thousandths * 10 + (text[at] - '0');
    for (; digits < 3; ++digits) thousandths *= 10;
  }
  int offset = 0;
  if (at < text.size() && (text[at] == '+' || text[at] == '-')) {
    const int h = number(at + 1, 2), m = number(at + 4, 2);
    if (h < 0 || m < 0 || text[at + 3] != ':' || text.size() != at + 6) return std::nullopt;
    offset = (h * 60 + m) * (text[at] == '-' ? -60 : 60);
  } else if (at + 1 != text.size() || text[at] != 'Z') return std::nullopt;
  // Days since 1970, counting years from March so a leap day comes last.
  const int64_t y = month <= 2 ? year - 1 : year, era = y / 400, inEra = y - era * 400;
  const int64_t days = era * 146097 + inEra * 365 + inEra / 4 - inEra / 100 + (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1 - 719468;
  return (double)(days * 86400 + hour * 3600 + minute * 60 + second - offset) + thousandths / 1000.0;
}

} // namespace som
