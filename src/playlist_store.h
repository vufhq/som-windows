#pragma once
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>
#include "account.h"
#include "playlist.h"

namespace som {

// How sending an edit or reading playlists went wrong, as far as syncing cares.
struct PlaylistSyncError {
  enum class Kind {
    Offline,      // no connection: keep the edit and try again later
    Unauthorized, // the account's session ended: keep the edit until the listener signs in again
    Rejected,     // the server will never accept this edit (its playlist was deleted on another device, say)
    Unavailable,  // the server is having trouble: keep the edit and try again later
  };
  Kind kind = Kind::Unavailable;
  int status = 0;
  bool operator==(const PlaylistSyncError&) const = default;
};

// The server side of playlists: SupabasePlaylists in the app, a fake in tests.
class PlaylistRemote {
public:
  virtual ~PlaylistRemote() = default;
  virtual Task<Result<std::vector<Playlist>, PlaylistSyncError>> Fetch() = 0;
  virtual Task<Result<void, PlaylistSyncError>> Send(PlaylistChange change) = 0;
};

// The listener's playlists: edits apply here at once, are kept in a file per account (with the edits the
// server hasn't confirmed yet), and are sent in order whenever there is a connection. Reading from the
// server lays any unsent edits back on top, so nothing appears to undo itself.
class PlaylistStore {
public:
  enum class Sync { Idle, Syncing, Offline, Failed };

  // `sleep` waits before trying again; false means don't.
  explicit PlaylistStore(std::function<double()> now = {}, std::function<Task<bool>(double)> sleep = {});
  PlaylistStore(const PlaylistStore&) = delete;

  const std::vector<Playlist>& Playlists() const { return playlists_; } // most recently changed first
  int Revision() const { return revision_; } // bumped whenever any of them changes
  Sync GetSync() const { return sync_; }
  const std::string& SyncMessage() const { return syncMessage_; } // when it failed
  bool IsLoaded() const { return loaded_; } // the server, or this PC's copy, has answered for the account
  bool IsOpen() const { return open_; }
  int UnsentCount() const { return (int)pending_.size(); }
  const Playlist* Find(const Uuid& id) const;

  // Shows the account's saved copy straight away, then syncs. `path` may be empty, to keep nothing.
  void Open(std::shared_ptr<PlaylistRemote> remote, std::wstring path);
  // Signed out: forgets everything in memory. The account's file stays for its next sign-in.
  void Close();

  // Makes a playlist, optionally starting with `songs`.
  std::optional<Uuid> Create(const std::string& name, const std::string& description = {}, const std::vector<Song>& songs = {});
  void Rename(const Uuid& id, const std::string& name, const std::string& description);
  void Delete(const Uuid& id);
  // Adds songs to the end, skipping any already in the playlist (and repeats within `songs`). Returns how
  // many were added.
  int Add(const std::vector<Song>& songs, const Uuid& id);
  void Remove(const std::vector<Uuid>& entries, const Uuid& id);
  // Moves the entries at `source` to come before the one at `destination`. When only some entries are
  // shown (those on the music server), places count among `shown`, and the hidden ones keep theirs.
  void Move(const Uuid& id, const std::vector<int>& source, int destination, const std::unordered_set<Uuid>* shown = nullptr);

  // Sends unsent edits, then reads the account's playlists and lays any still unsent on top.
  Task<void> Refresh();

private:
  void Record(PlaylistChange change);
  void ScheduleFlush();
  Task<bool> Drain(int generation);
  void Settle(const PlaylistSyncError& error);
  void ScheduleRetry();
  void SetSync(Sync sync, std::string message = {}) { sync_ = sync; syncMessage_ = std::move(message); }
  void Save() const;
  void Load();

  const std::function<double()> now_;
  const std::function<Task<bool>(double)> sleep_;
  std::vector<Playlist> playlists_;
  int revision_ = 0;
  std::vector<PlaylistChange> pending_;
  Sync sync_ = Sync::Idle;
  std::string syncMessage_;
  bool loaded_ = false, open_ = false, fetching_ = false, retrying_ = false;
  std::shared_ptr<PlaylistRemote> remote_;
  std::wstring path_;
  Task<void> flush_;
  int generation_ = 0; // bumped as an account opens or closes, so late answers for another are dropped
  double retryDelay_ = 5;
  std::shared_ptr<int> alive_ = std::make_shared<int>();
};

// Playlists in the Supabase project, through its REST API, signed as the listener.
class SupabasePlaylists : public PlaylistRemote {
public:
  using SendRequest = std::function<Account::Answer<net::Response>(net::Request)>;
  static constexpr int kPageSize = 1000;

  SupabasePlaylists(std::string base, SendRequest send) : base_(std::move(base)), send_(std::move(send)) {}
  Task<Result<std::vector<Playlist>, PlaylistSyncError>> Fetch() override;
  Task<Result<void, PlaylistSyncError>> Send(PlaylistChange change) override;

  static net::Request ListRequest(const std::string& base);
  static net::Request EntriesRequest(const std::string& base, int offset);
  static net::Request RequestFor(const PlaylistChange& change, const std::string& base);
  static std::optional<PlaylistSyncError> Check(int status); // nothing when it went well

private:
  static Task<Result<std::string, PlaylistSyncError>> Perform(SendRequest send, net::Request request);
  const std::string base_;
  const SendRequest send_;
};

// Postgres' timestamptz text, as PostgREST sends it: 2026-12-10T18:13:16.801234+00:00.
std::optional<Date> ParsePostgresTime(std::string text);

} // namespace som
