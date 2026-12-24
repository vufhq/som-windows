#include "app_model.h"
#include "secrets.h"

namespace som {

AppModel::AppModel(MakeAudioDevice speakers, MusicServer::Request music)
    : settings(LoadSettings()), musicServer(std::move(music)), serverIndex(musicServer, ServerIndex::DefaultPath()), audioHost(std::move(speakers), {}), player(&serverIndex) {
  musicServer.SetConfig(ServerConfiguration(settings));
  audioHost.headers = [this](const std::string& url) { return musicServer.HeadersFor(url); };
  player.StartWithVolume(settings.volume);
  player.onVolume = [this](float volume) { settings.volume = volume; SaveSettingsSoon(); };
  player.onSongStarted = [this](const Song& song) { library.AddRecent(song); };
  player.Attach(&audioHost);
  // The list of songs kept from last time, then a fresh one if the server has changed since.
  async::Spawn([this, alive = std::weak_ptr<int>(alive_)]() -> Task<void> {
    if (alive.expired()) co_return;
    co_await serverIndex.LoadSaved();
    if (!alive.expired()) serverIndex.RefreshList(ServerIndex::Refresh::Automatic);
  });
  if (!library.Recent().empty()) player.Restore(library.Recent().front());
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

void AppModel::Announce(std::string message) { notice_ = {std::move(message), notice_.serial + 1}; }

void AppModel::SaveSettingsSoon() {
  if (!saving_) saving_ = async::After(0.5, [this] { SaveSettingsNow(); });
}

void AppModel::SaveSettingsNow() {
  async::CancelTimer(std::exchange(saving_, 0));
  SaveSettings(settings);
}

} // namespace som
