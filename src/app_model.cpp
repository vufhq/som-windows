#include "app_model.h"
#include "files.h"
#include "secrets.h"
#include "util.h"

namespace som {
namespace {

std::wstring ProfileFile(const wchar_t* name) {
  const std::wstring folder = files::Roaming();
  return folder.empty() ? L"" : folder + L"\\" + name;
}

} // namespace

AppModel::AppModel(Outside outside)
    : settings(LoadSettings()), catalog(std::move(outside.catalog)), lyrics(std::move(outside.lyrics)), musicServer(std::move(outside.music)), serverIndex(musicServer, ServerIndex::DefaultPath()),
      audioHost(std::move(outside.speakers), {}), player(&serverIndex), account(std::move(outside.project), AccountStorage(), std::move(outside.account)),
      listening(ProfileFile(L"listening.json")), blocklist(ProfileFile(L"hidden.json")), autoplay(Sources(), settings.autoplay), forYou(Sources()),
      networkWatch_([this] { musicServer.NetworkChanged(); }) {
  musicServer.SetConfig(ServerConfiguration(settings));
  if (outside.watchNetwork) networkWatch_.Start();
  audioHost.headers = [this](const std::string& url) { return musicServer.HeadersFor(url); };
  player.StartWithVolume(settings.volume);
  player.onVolume = [this](float volume) { settings.volume = volume; SaveSettingsSoon(); };
  player.onSongStarted = [this](const Song& song) { library.AddRecent(song); };
  player.onSongLeft = [this](const Player::Played& played) { listening.Record(played); };
  // The end of an album, playlist or queue is a cue to find more, before the music stops.
  player.onRunningLow = [this] { autoplay.Refill(); };
  player.Attach(&audioHost);
  // The list of songs kept from last time, then a fresh one if the server has changed since.
  async::Spawn([this, alive = std::weak_ptr<int>(alive_)]() -> Task<void> {
    if (alive.expired()) co_return;
    co_await serverIndex.LoadSaved();
    if (!alive.expired()) serverIndex.RefreshList(ServerIndex::Refresh::Automatic);
  });
  if (!library.Recent().empty()) player.Restore(library.Recent().front());
  account.onChange = [this] { AccountChanged(); };
  AccountChanged();
  async::Spawn([this, alive = std::weak_ptr<int>(alive_)]() -> Task<void> { if (!alive.expired()) co_await account.Resume(); });
}

AppModel::~AppModel() {
  albumPlay_.Cancel();
  if (saving_) SaveSettingsNow();
}

void AppModel::BecameActive() {
  musicServer.NetworkMayHaveChanged();
  serverIndex.RefreshList(ServerIndex::Refresh::Automatic);
}

void AppModel::ApplyMusicServerSettings() {
  musicServer.SetConfig(ServerConfiguration(settings));
  if (onServerChanged) onServerChanged();
  serverIndex.SettingsChanged();
}

std::optional<MusicServer::Configuration> AppModel::ServerConfiguration(const Settings& settings) {
  const auto secret = [](std::string_view name) { return secrets::Get(name).value_or(""); };
  return MusicServer::Configuration::Make(settings.libraryServer, settings.libraryAwayServer, secret(secrets::kLibraryApiKey),
                                          MusicServer::AccessToken::Make(secret(secrets::kLibraryAccessId), secret(secrets::kLibraryAccessSecret)));
}

void AppModel::PlayAlbum(int64_t id) {
  albumPlay_.Cancel();
  if (const Song* current = player.Current(); current && current->albumId == id && player.Loaded()) return player.Toggle();
  if (server_id::IsServer(id)) {
    if (const ServerAlbum* album = serverIndex.AlbumWith(id)) player.Play(album->songs, 0);
    return;
  }
  catalog.LoadAlbumIfNeeded(id);
  const AlbumPage& page = catalog.AlbumFor(id);
  if (page.state == Load::Ready) {
    if (!page.songs.empty()) player.Play(page.songs, 0);
    return;
  }
  albumPlay_ = CancelToken::Make();
  PlayAlbumWhenLoaded(id, albumPlay_);
}

Task<void> AppModel::PlayAlbumWhenLoaded(int64_t id, CancelToken cancel) {
  for (;;) {
    co_await async::Sleep(0.12);
    if (cancel.Cancelled()) co_return;
    const AlbumPage& page = catalog.AlbumFor(id);
    if (page.state == Load::Ready && !page.songs.empty()) player.Play(page.songs, 0);
    if (page.state == Load::Ready || page.state == Load::Failed) co_return;
  }
}

// --- The account ------------------------------------------------------------------------------------

Account::Storage AppModel::AccountStorage() {
  return {[] { return secrets::Get(secrets::kAccountSession); }, [](std::optional<std::string> session) { secrets::Set(secrets::kAccountSession, session.value_or("")); },
          [this] { return settings.email; }, [this](const std::string& email) { settings.email = email; SaveSettingsNow(); }};
}

// Opens the signed-in account's playlists, or closes them and stops playback on sign-out.
void AppModel::AccountChanged() {
  const AuthUser* user = account.User();
  if (!user) {
    playlists.Close();
    player.Pause();
    return;
  }
  // Each account keeps its own copy, so a second person signing in on the same PC sees only theirs.
  const auto id = Uuid::Parse(user->id);
  const auto send = [this, alive = std::weak_ptr<int>(alive_)](net::Request request) {
    using Answer = Result<net::Response, AccountError>;
    return alive.expired() ? Task<Answer>::Of(AccountError{AccountError::Kind::Offline}) : account.Authorized(std::move(request));
  };
  playlists.Open(std::make_shared<SupabasePlaylists>(account.Config()->url, send),
                 id ? ProfileFile((L"accounts\\" + Widen(id->Lower()) + L"\\playlists.json").c_str()) : L"");
}

Task<void> AppModel::SignOut() {
  player.Pause();
  co_await account.SignOut();
}

void AppModel::AddToPlaylist(const std::vector<Song>& songs, const Uuid& id) {
  const Playlist* playlist = playlists.Find(id);
  if (!playlist) return;
  const std::string name = playlist->name;
  const int added = playlists.Add(songs, id);
  if (added == 0) Announce(songs.size() == 1 ? "Already in " + name : "Those songs are already in " + name);
  else if (added == 1) Announce("Added to " + name);
  else Announce("Added " + std::to_string(added) + " songs to " + name);
}

// --- Recommendations --------------------------------------------------------------------------------

void AppModel::SetAutoplay(bool enabled) {
  settings.autoplay = enabled;
  SaveSettingsNow();
  autoplay.SetEnabled(enabled);
}

std::vector<ArtistRef> AppModel::TopArtists(size_t limit) const {
  std::vector<Song> kept;
  for (const Playlist& p : playlists.Playlists()) for (const PlaylistEntry& e : p.entries) kept.push_back(e.song);
  std::map<int64_t, std::string> names;
  for (const auto* list : {&library.Liked(), &library.Recent(), &std::as_const(kept)}) for (const Song& s : *list) if (s.artistId) names.emplace(s.artistId, s.artist);
  std::vector<ArtistRef> out;
  for (const int64_t id : recommender::TopArtists(recommender::TasteOf(library.Liked(), library.Recent(), kept), limit))
    if (const auto name = names.find(id); name != names.end()) out.push_back({id, name->second});
  return out;
}

void AppModel::NotInterested(const Song& song) {
  const Song copy = song; // it may be in a list that is about to change
  blocklist.HideSong(copy);
  DropFromRecommendations([&](const Song& s) { return s.id == copy.id; });
  Announce("You won't get \u201C" + copy.title + "\u201D in recommendations");
}

void AppModel::NotInterestedInArtistOf(const Song& song) {
  const Song copy = song;
  blocklist.HideArtistOf(copy);
  DropFromRecommendations([&](const Song& s) { return s.artistId == copy.artistId; });
  Announce("You won't get " + copy.artist + " in recommendations");
}

void AppModel::DropFromRecommendations(const std::function<bool(const Song&)>& matches) {
  player.RemoveQueuedAutoplay(matches);
  if (const Song* current = player.Current(); current && player.CurrentOrigin() == Player::Origin::Autoplay && matches(*current)) player.Next();
  forYou.RefreshIfNeeded(true);
}

void AppModel::Announce(std::string message) { notice_ = {std::move(message), notice_.serial + 1}; }

void AppModel::SaveSettingsSoon() {
  if (!saving_) saving_ = async::After(0.5, [this] { SaveSettingsNow(); });
}

void AppModel::SaveSettingsNow() {
  async::CancelTimer(std::exchange(saving_, 0));
  SaveSettings(settings);
}

} // namespace som
