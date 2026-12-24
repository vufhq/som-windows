#include "test.h"
#include <algorithm>
#include <set>
#include "dates.h"
#include "files.h"
#include "fixtures.h"
#include "json.h"
#include "playlist_store.h"

using namespace som;
using S = std::string;
using Numbers = std::vector<int64_t>;
using Kind = PlaylistSyncError::Kind;
using Sync = PlaylistStore::Sync;

namespace {

Song Track(int64_t id) {
  Song s = fixtures::MakeSong(id);
  s.artwork = "https://is1-ssl.mzstatic.com/image/thumb/" + std::to_string(id) + "/100x100bb.jpg";
  s.durationMs = 200'000;
  return s;
}
PlaylistEntry Entry(int64_t song, double position) { return {Uuid::New(), position, Track(song), dates::kDistantPast}; }

// The server side of playlists, in memory.
struct FakeRemote : PlaylistRemote {
  std::vector<Playlist> server;
  std::vector<PlaylistChange> sent;
  std::optional<PlaylistSyncError> failure;
  std::function<bool(const PlaylistChange&)> refuse; // changes the server won't have
  bool holdFetch = false;
  std::optional<async::Promise<>> held;

  Task<Result<std::vector<Playlist>, PlaylistSyncError>> Fetch() override {
    if (std::exchange(holdFetch, false)) { held.emplace(); co_await held->GetTask(); }
    if (failure) co_return *failure;
    co_return server;
  }
  Task<Result<void, PlaylistSyncError>> Send(PlaylistChange change) override {
    co_await async::NextTurn();
    if (failure) co_return *failure;
    if (refuse && refuse(change)) co_return PlaylistSyncError{Kind::Rejected, 409};
    sent.push_back(change);
    change.Apply(server, dates::Now());
    co_return Result<void, PlaylistSyncError>();
  }
  const Playlist* Find(const Uuid& id) const { for (const auto& p : server) if (p.id == id) return &p; return nullptr; }
};

// Retries are switched off; each test drives syncing itself.
std::unique_ptr<PlaylistStore> Store() { return std::make_unique<PlaylistStore>(nullptr, [](double) { return Task<bool>::Of(false); }); }
Numbers IdsIn(const Playlist* p) { return p ? fixtures::Ids(p->Songs()) : Numbers{-1}; }
bool Synced(const PlaylistStore& s) { return test::Until([&] { return s.IsLoaded() && s.GetSync() == Sync::Idle && s.UnsentCount() == 0; }, 2); }
const char* KindOf(const PlaylistChange& c) { return std::array{"create", "rename", "delete", "add", "remove", "move"}[c.what.index()]; }

} // namespace

TEST(playlists, EditsShowAtOnceAndReachTheServerInOrder) {
  const auto remote = std::make_shared<FakeRemote>();
  const auto lists = Store();
  lists->Open(remote, {});
  CHECK(Synced(*lists));
  const auto id = lists->Create("  Night drive  ", "", {Track(1), Track(2), Track(1)});
  REQUIRE(id.has_value());
  CHECK_EQ(lists->Find(*id)->name, S("Night drive"));
  CHECK_EQ(IdsIn(lists->Find(*id)), (Numbers{1, 2}));
  // Songs already in the playlist are skipped.
  CHECK_EQ(lists->Add({Track(2), Track(3)}, *id), 1);
  CHECK_EQ(lists->Add({Track(3)}, *id), 0);
  lists->Move(*id, {2}, 0);
  CHECK_EQ(IdsIn(lists->Find(*id)), (Numbers{3, 1, 2}));
  lists->Remove({lists->Find(*id)->entries[1].id}, *id);
  lists->Rename(*id, "Late drive", "for the highway");
  CHECK(Synced(*lists));
  std::vector<S> kinds;
  for (const auto& c : remote->sent) kinds.push_back(KindOf(c));
  CHECK_EQ(kinds, (std::vector<S>{"create", "add", "add", "move", "remove", "rename"}));
  CHECK_EQ(IdsIn(remote->Find(*id)), (Numbers{3, 2}));
  CHECK_EQ(remote->Find(*id)->name, S("Late drive"));
  CHECK_EQ(IdsIn(lists->Find(*id)), (Numbers{3, 2}));
  // Nothing can be made without a name.
  CHECK(!lists->Create("   "));

  // With a song hidden (not on the music server), moves count among the songs shown.
  const auto mixed = lists->Create("Mixed", "", {Track(1), Track(2), Track(3), Track(4)});
  REQUIRE(mixed.has_value());
  const auto all = lists->Find(*mixed)->entries;
  std::unordered_set<Uuid> shown;
  for (const auto& e : all) if (e.song.id != 2) shown.insert(e.id);
  lists->Move(*mixed, {2}, 0, &shown); // the 4th song, 3rd shown, to the top
  CHECK_EQ(IdsIn(lists->Find(*mixed)), (Numbers{4, 1, 2, 3}));
  lists->Move(*mixed, {0}, 3, &shown); // and back to the end
  CHECK_EQ(IdsIn(lists->Find(*mixed)), (Numbers{1, 2, 3, 4}));
  for (const auto& e : lists->Find(*mixed)->entries) if (e.song.id == 2) CHECK_EQ(e.position, all[1].position);
}

TEST(playlists, OfflineEditsWaitAndSurviveARead) {
  const auto remote = std::make_shared<FakeRemote>();
  const Uuid elsewhere = Uuid::New();
  remote->server = {{elsewhere, "From the Mac", "", dates::kDistantPast, dates::kDistantPast, {Entry(1, 1)}}};
  const auto lists = Store();
  lists->Open(remote, {});
  CHECK(test::Until([&] { return lists->Playlists().size() == 1; }, 2));
  remote->failure = PlaylistSyncError{Kind::Offline};
  const auto id = lists->Create("On the train", "", {Track(7)});
  REQUIRE(id.has_value());
  CHECK(test::Until([&] { return lists->GetSync() == Sync::Offline; }, 2));
  CHECK_EQ(lists->UnsentCount(), 2);
  CHECK_EQ(IdsIn(lists->Find(*id)), (Numbers{7}));
  // Back online, and meanwhile the Mac added a song to its playlist.
  remote->failure.reset();
  remote->server[0].entries.push_back(Entry(9, 2));
  test::Wait(lists->Refresh());
  CHECK(lists->UnsentCount() == 0 && lists->GetSync() == Sync::Idle && lists->Playlists().size() == 2);
  CHECK_EQ(IdsIn(lists->Find(elsewhere)), (Numbers{1, 9}));
  CHECK_EQ(IdsIn(remote->Find(*id)), (Numbers{7}));
}

TEST(playlists, AnEditMadeWhileReadingIsNeitherLostNorSentEarly) {
  const auto remote = std::make_shared<FakeRemote>();
  const auto lists = Store();
  lists->Open(remote, {});
  CHECK(Synced(*lists));
  remote->holdFetch = true;
  const auto refresh = lists->Refresh();
  CHECK(test::Until([&] { return remote->held.has_value(); }, 2));
  const auto id = lists->Create("Mid-read");
  REQUIRE(id.has_value());
  // The read was taken before the edit was sent, so sending now would let the read hide it.
  test::Wait(async::Sleep(0.02));
  CHECK(remote->sent.empty());
  remote->held->Resolve();
  test::Wait(refresh);
  CHECK(lists->Find(*id) && lists->Find(*id)->name == "Mid-read");
  CHECK(Synced(*lists));
  CHECK(remote->sent.size() == 1 && remote->server.size() == 1 && remote->server[0].id == *id);
}

TEST(playlists, AnEditTheServerRefusesIsDroppedAndTheRestStillSend) {
  const auto remote = std::make_shared<FakeRemote>();
  const auto lists = Store();
  lists->Open(remote, {});
  CHECK(Synced(*lists));
  const auto keep = lists->Create("Keep");
  REQUIRE(keep.has_value());
  CHECK(Synced(*lists));
  // Deleted on another device: adding to it can never succeed.
  remote->refuse = [&](const PlaylistChange& c) { return std::holds_alternative<PlaylistChange::Add>(c.what) && c.PlaylistId() == *keep; };
  lists->Add({Track(1)}, *keep);
  const auto other = lists->Create("Other");
  REQUIRE(other.has_value());
  CHECK(Synced(*lists));
  CHECK(remote->sent.back().PlaylistId() == *other);
  // The next read shows the server's version.
  test::Wait(lists->Refresh());
  CHECK_EQ(IdsIn(lists->Find(*keep)), (Numbers{}));
}

TEST(playlists, TheSavedCopyKeepsUnsentEditsAcrossLaunches) {
  const std::wstring file = test::NewProfile() + L"\\Roaming\\som\\accounts\\someone\\playlists.json";
  const auto remote = std::make_shared<FakeRemote>();
  remote->failure = PlaylistSyncError{Kind::Offline};
  const auto first = Store();
  first->Open(remote, file);
  const auto id = first->Create("Offline mix", "夜", {Track(4), Track(5)});
  REQUIRE(id.has_value());
  CHECK(test::Until([&] { return first->GetSync() == Sync::Offline; }, 2));
  first->Close();
  CHECK(first->Playlists().empty());
  const auto second = Store();
  second->Open(remote, file);
  CHECK_EQ(IdsIn(second->Find(*id)), (Numbers{4, 5}));
  CHECK_EQ(second->Find(*id)->description, S("夜"));
  CHECK_EQ(second->UnsentCount(), 2);
  remote->failure.reset();
  test::Wait(second->Refresh());
  CHECK_EQ(second->UnsentCount(), 0);
  CHECK_EQ(IdsIn(remote->Find(*id)), (Numbers{4, 5}));
}

TEST(playlists, SigningOutDiscardsAnswersStillOnTheirWay) {
  const auto remote = std::make_shared<FakeRemote>();
  remote->server = {{Uuid::New(), "Someone's", "", 0, 0, {}}};
  auto lists = Store();
  remote->holdFetch = true;
  lists->Open(remote, {});
  CHECK(test::Until([&] { return remote->held.has_value(); }, 2));
  lists->Close();
  remote->held->Resolve();
  test::Wait(async::Sleep(0.03));
  CHECK(lists->Playlists().empty() && !lists->IsOpen() && !lists->Create("After sign-out"));
  // And when the whole store has gone.
  remote->holdFetch = true;
  remote->held.reset();
  lists->Open(remote, {});
  CHECK(test::Until([&] { return remote->held.has_value(); }, 2));
  lists.reset();
  remote->held->Resolve();
  test::Wait(async::Sleep(0.03));
}

TEST(playlists, AFailedSyncTriesAgainLessAndLessOften) {
  const auto remote = std::make_shared<FakeRemote>();
  remote->failure = PlaylistSyncError{Kind::Unavailable, 503};
  std::vector<double> waits;
  PlaylistStore lists(nullptr, [&](double seconds) { waits.push_back(seconds); return Task<bool>::Of(waits.size() < 8); });
  lists.Open(remote, {});
  CHECK(test::Until([&] { return waits.size() == 8; }, 2));
  CHECK_EQ(waits, (std::vector<double>{5, 10, 20, 40, 80, 120, 120, 120}));
  CHECK(lists.GetSync() == Sync::Failed && lists.SyncMessage() == "Playlists couldn't sync. som will try again.");
}

// A file as the Mac writes it: playlists, and one of every kind of edit still to send.
TEST(playlists, TheMacsFileReadsAndOursReadsBack) {
  const std::wstring file = test::NewProfile() + L"\\playlists.json";
  const S list = "E621E1F8-C36C-495A-93FC-0C247A3E6E5F", entry = "0D7B8F5E-3C0B-4F0C-9A55-2A4B7D1C9E10";
  const S song = R"({"trackId":-9223372036854775001,"trackName":"夜の海","artistName":"青い灯台","kind":"song","trackTimeMillis":200000,"collectionId":-5,"collectionName":"夜の海"})";
  const S row = "{\"id\":\"" + entry + "\",\"position\":1.5,\"addedAt\":1796926396.801,\"song\":" + song + "}";
  files::Write(file, "{\"version\":1,\"playlists\":[{\"id\":\"" + list + "\",\"name\":\"Mix\",\"description\":\"\",\"createdAt\":1796926396,\"updatedAt\":1796926397.5,\"entries\":[" + row + "]}],"
    "\"pending\":[{\"create\":{\"id\":\"" + list + "\",\"name\":\"Mix\",\"description\":\"\",\"at\":1796926396}},{\"rename\":{\"id\":\"" + list + "\",\"name\":\"Mix\",\"description\":\"d\"}},"
    "{\"add\":{\"playlist\":\"" + list + "\",\"entries\":[" + row + "]}},{\"move\":{\"playlist\":\"" + list + "\",\"entry\":\"" + entry + "\",\"position\":0.25}},"
    "{\"remove\":{\"playlist\":\"" + list + "\",\"entries\":[\"" + entry + "\"]}},{\"delete\":{\"id\":\"" + list + "\"}}]}");
  const auto remote = std::make_shared<FakeRemote>();
  remote->failure = PlaylistSyncError{Kind::Offline};
  const auto lists = Store();
  lists->Open(remote, file);
  CHECK_EQ(lists->UnsentCount(), 6);
  REQUIRE(lists->Playlists().size() == 1);
  CHECK(lists->Playlists()[0].entries[0].song.id == -9223372036854775001 && lists->Playlists()[0].updatedAt == 1796926397.5);
  const auto before = json::Value::Parse(files::Read(file).value_or(""));
  const auto created = lists->Create("Another"); // writes the file again
  REQUIRE(created.has_value());
  const auto after = json::Value::Parse(files::Read(file).value_or(""));
  REQUIRE(after["pending"].Items().size() == 7);
  for (size_t i = 0; i < 6; ++i) {
    const auto &a = before["pending"].Items()[i], &b = after["pending"].Items()[i];
    CHECK_EQ(b.Members()[0].first, a.Members()[0].first);
    for (const auto& [key, value] : a.Members()[0].second.Members())
      if (key != "entries" || a.Members()[0].first == "remove") CHECK_EQ(json::Write(b.Members()[0].second[key]), json::Write(value));
  }
  CHECK_EQ(after["pending"].Items()[2]["add"]["entries"].Items()[0]["song"]["trackId"].Int(), int64_t(-9223372036854775001));
}

// --- SupabasePlaylistsTests

namespace { const S kBase = "https://abcdefghijklmnopqrst.supabase.co"; }

TEST(playlists, EditsBecomeIdempotentRestCalls) {
  const auto request = [](PlaylistChange change) { return SupabasePlaylists::RequestFor(change, kBase); };
  const auto prefer = [](const net::Request& r) { for (const auto& [k, v] : r.headers) if (k == "Prefer") return v; return S(); };
  const auto keys = [](const json::Value& v) { std::set<S> out; for (const auto& [k, x] : v.Members()) out.insert(k); return out; };
  const Uuid list = *Uuid::Parse("11111111-2222-3333-4444-555555555555");
  PlaylistEntry entry = Entry(42, 1.5);
  entry.id = *Uuid::Parse("AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE");

  const auto create = request({PlaylistChange::Create{list, "Mix", "d", 0}});
  CHECK(create.method == "POST" && create.url == kBase + "/rest/v1/playlists?on_conflict=id");
  CHECK_EQ(prefer(create), S("resolution=ignore-duplicates,return=minimal"));
  const auto created = json::Value::Parse(create.body);
  REQUIRE(created.Items().size() == 1);
  CHECK_EQ(created.Items()[0]["id"].Str(), S("11111111-2222-3333-4444-555555555555"));
  // The server decides who owns a row; the app never says.
  CHECK(keys(created.Items()[0]) == (std::set<S>{"id", "name", "description"}));

  const auto add = request({PlaylistChange::Add{list, {entry}}});
  CHECK(add.method == "POST" && add.url == kBase + "/rest/v1/playlist_tracks?on_conflict=id");
  const auto rows = json::Value::Parse(add.body);
  CHECK(keys(rows.Items()[0]) == (std::set<S>{"id", "playlist_id", "position", "song"}));
  CHECK_EQ(rows.Items()[0]["id"].Str(), S("aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee"));
  // The same field names library.json uses.
  const json::Value& song = rows.Items()[0]["song"];
  CHECK(song["trackId"].Int() == 42 && song["trackName"].Str() == "Song 42" && song["kind"].Str() == "song");

  const auto rename = request({PlaylistChange::Rename{list, "New", ""}});
  CHECK(rename.method == "PATCH" && rename.url == kBase + "/rest/v1/playlists?id=eq.11111111-2222-3333-4444-555555555555");
  CHECK(keys(json::Value::Parse(rename.body)) == (std::set<S>{"name", "description"}));
  const auto remove = request({PlaylistChange::Remove{list, {entry.id, list}}});
  CHECK(remove.method == "DELETE" && remove.body.empty());
  CHECK_EQ(remove.url, kBase + "/rest/v1/playlist_tracks?id=in.(aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee,11111111-2222-3333-4444-555555555555)");
  const auto move = request({PlaylistChange::Move{list, entry.id, 0.25}});
  CHECK(move.method == "PATCH" && move.body == "{\"position\":0.25}");
  const auto gone = request({PlaylistChange::Delete{list}});
  CHECK(gone.method == "DELETE" && gone.url.starts_with(kBase + "/rest/v1/playlists?id=eq."));
}

TEST(playlists, StatusesDecideWhetherAnEditWaitsOrIsDropped) {
  CHECK(!SupabasePlaylists::Check(201) && !SupabasePlaylists::Check(204));
  CHECK(SupabasePlaylists::Check(401) == (PlaylistSyncError{Kind::Unauthorized, 401}));
  for (int status : {400, 403, 404, 409}) CHECK(SupabasePlaylists::Check(status) == (PlaylistSyncError{Kind::Rejected, status}));
  for (int status : {408, 425, 429, 500, 503}) CHECK(SupabasePlaylists::Check(status) == (PlaylistSyncError{Kind::Unavailable, status}));
}

TEST(playlists, ReadingBuildsPlaylistsAndSkipsABrokenEntry) {
  const S list = "11111111-2222-3333-4444-555555555555";
  std::vector<S> urls;
  SupabasePlaylists remote(kBase, [&](net::Request r) {
    urls.push_back(r.url);
    net::Response reply;
    reply.status = 200;
    reply.body = r.url.find("/playlists?") != S::npos
      ? "[{\"id\":\"" + list + R"(","name":"Mix","description":null,"created_at":"2026-12-10T18:13:16.801234+00:00","updated_at":"2026-12-10T18:20:00+00:00"}])"
      : "[{\"id\":\"" + Uuid::New().Str() + "\",\"playlist_id\":\"" + list + "\",\"position\":2,\"song\":" + json::Write(SongValue(Track(7))) + R"(,"added_at":"2026-12-10T18:14:00.5+00:00"},)" +
        "{\"id\":\"" + Uuid::New().Str() + "\",\"playlist_id\":\"" + list + R"(","position":1,"song":{"trackName":"no id"},"added_at":"2026-12-10T18:14:00+00:00"}])";
    return Account::Answer<net::Response>::Of(reply);
  });
  const auto lists = test::Wait(remote.Fetch());
  REQUIRE(lists && lists.Value().size() == 1);
  const Playlist& mix = lists.Value()[0];
  CHECK(mix.name == "Mix" && mix.description.empty() && mix.createdAt == 1'796'926'396.801);
  CHECK_EQ(IdsIn(&mix), (Numbers{7}));
  CHECK(urls.size() == 2 && urls[1].find("limit=1000&offset=0") != S::npos);
}

TEST(playlists, LongPlaylistsAreReadAPageAtATime) {
  const S list = "11111111-2222-3333-4444-555555555555";
  int asked = 0;
  SupabasePlaylists remote(kBase, [&](net::Request r) {
    net::Response reply;
    reply.status = 200;
    if (r.url.find("/playlists?") != S::npos) {
      reply.body = "[{\"id\":\"" + list + R"(","name":"Mix","description":"","created_at":"2026-12-10T18:13:16Z","updated_at":"2026-12-10T18:20:00Z"}])";
      return Account::Answer<net::Response>::Of(reply);
    }
    ++asked;
    const int count = r.url.ends_with("offset=0") ? 1000 : r.url.ends_with("offset=1000") ? 20 : 0;
    json::Value rows = json::Value::Array();
    for (int i = 0; i < count; ++i) {
      const int n = i + (count == 20 ? 1000 : 0) + 1;
      rows.Push(json::Value::Object().Set("id", Uuid::New().Str()).Set("playlist_id", list).Set("position", n).Set("song", SongValue(Track(n))).Set("added_at", "2026-12-10T18:14:00Z"));
    }
    reply.body = json::Write(rows);
    return Account::Answer<net::Response>::Of(reply);
  });
  const auto lists = test::Wait(remote.Fetch());
  REQUIRE(lists && lists.Value().size() == 1);
  CHECK(asked == 2 && lists.Value()[0].entries.size() == 1020 && lists.Value()[0].entries.back().song.id == 1020);
}

TEST(playlists, PostgresTimestampsParse) {
  CHECK(ParsePostgresTime("2026-12-10T18:13:16.801234+00:00") == 1'796'926'396.801);
  CHECK(ParsePostgresTime("2026-12-10 18:13:16+00:00") == 1'796'926'396.0);
  CHECK(ParsePostgresTime("2026-12-10T18:13:16.8Z") == 1'796'926'396.8);
  CHECK(ParsePostgresTime("2026-12-10T20:43:16+02:30") == 1'796'926'396.0);
  CHECK(ParsePostgresTime("2024-02-29T00:00:00Z") == 1'709'164'800.0);
  for (const char* bad : {"not a time", "", "2026-12-10", "2026-13-10T18:13:16Z", "2026-12-10T18:13:16", "2026-12-10T18:13:16+0"}) CHECK(!ParsePostgresTime(bad));
}
