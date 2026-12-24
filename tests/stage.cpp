#include "stage.h"
#include <windows.h>
#include <algorithm>
#include "artwork.h"
#include "imgui_internal.h"
#include "json.h"
#include "secrets.h"
#include "settings.h"
#include "test.h"
#include "util.h"

namespace stage {

using namespace som;
using json::Quote;

// --- The web ---

const Web::Told* Web::Find(const std::string& url) const {
  for (auto it = told_.rbegin(); it != told_.rend(); ++it) if (url.find(it->part) != std::string::npos) return &*it;
  return nullptr;
}
namespace {
net::Response ResponseOf(int status, const std::string& body) {
  net::Response r;
  r.status = status;
  r.body = body;
  if (!status) r.error = net::Error::ConnectionLost;
  return r;
}
} // namespace

void Web::Answer(const std::string& part, const std::string& body, int status) {
  told_.push_back({part, body, status});
  std::vector<Waiting> now;
  for (size_t i = 0; i < waiting_.size();) {
    if (waiting_[i].url.find(part) == std::string::npos) { ++i; continue; }
    now.push_back(std::move(waiting_[i]));
    waiting_.erase(waiting_.begin() + (ptrdiff_t)i);
  }
  for (Waiting& w : now) w.answer.Resolve(ResponseOf(status, body));
}
int Web::Asked(const std::string& part) const { return (int)std::ranges::count_if(asked_, [&](const std::string& url) { return url.find(part) != std::string::npos; }); }

std::function<Task<net::Response>(std::string, CancelToken)> Web::Fetch() {
  return [this](std::string url, CancelToken) {
    asked_.push_back(url);
    if (const Told* told = Find(url)) return Task<net::Response>::Of(ResponseOf(told->status, told->body));
    waiting_.push_back({std::move(url), {}});
    return waiting_.back().answer.GetTask();
  };
}

std::string Web::Json(const std::vector<Song>& songs, const std::vector<Album>& albums) {
  std::string items;
  const auto add = [&](const std::string& item) { items += (items.empty() ? "" : ",") + item; };
  for (const Album& a : albums)
    add("{\"wrapperType\":\"collection\",\"collectionId\":" + std::to_string(a.id) + ",\"collectionName\":" + Quote(a.title) + ",\"artistName\":" + Quote(a.artist) + ",\"artistId\":" + std::to_string(a.artistId) +
        ",\"artworkUrl100\":" + Quote(a.artwork) + ",\"primaryGenreName\":" + Quote(a.genre) + ",\"releaseDate\":" + Quote(a.releaseDate) + ",\"copyright\":" + Quote(a.copyright) +
        ",\"collectionViewUrl\":" + Quote(a.viewUrl) + ",\"trackCount\":" + std::to_string(a.trackCount) + (a.explicit_ ? ",\"collectionExplicitness\":\"explicit\"" : "") + "}");
  for (const Song& s : songs)
    add("{\"wrapperType\":\"track\",\"kind\":\"song\",\"trackId\":" + std::to_string(s.id) + ",\"trackName\":" + Quote(s.title) + ",\"artistName\":" + Quote(s.artist) + ",\"artistId\":" + std::to_string(s.artistId) +
        ",\"collectionId\":" + std::to_string(s.albumId) + ",\"collectionName\":" + Quote(s.album) + ",\"trackTimeMillis\":" + std::to_string(s.durationMs) + ",\"artworkUrl100\":" + Quote(s.artwork) +
        ",\"trackNumber\":" + std::to_string(s.trackNumber) + ",\"discNumber\":" + std::to_string(s.discNumber) + ",\"primaryGenreName\":" + Quote(s.genre) + ",\"releaseDate\":" + Quote(s.releaseDate) +
        ",\"trackViewUrl\":" + Quote(s.viewUrl) + (s.explicit_ ? ",\"trackExplicitness\":\"explicit\"" : "") + "}");
  return "{\"results\":[" + items + "]}";
}

void Web::Chart(const std::vector<Song>& songs, const std::vector<Album>& albums) {
  std::string ids, list;
  for (const Song& s : songs) ids += std::string(ids.empty() ? "" : ",") + "{\"id\":\"" + std::to_string(s.id) + "\"}";
  for (const Album& a : albums)
    list += std::string(list.empty() ? "" : ",") + "{\"id\":\"" + std::to_string(a.id) + "\",\"name\":" + Quote(a.title) + ",\"artistName\":" + Quote(a.artist) + ",\"artistId\":\"" + std::to_string(a.artistId) +
            "\",\"artworkUrl100\":" + Quote(a.artwork) + ",\"releaseDate\":" + Quote(a.releaseDate) + "}";
  Answer("/lookup?id=", Json(songs));
  Answer("songs.json", "{\"feed\":{\"results\":[" + ids + "]}}");
  Answer("albums.json", "{\"feed\":{\"results\":[" + list + "]}}");
}
void Web::Search(const std::vector<Song>& songs, const std::vector<Album>& albums, const std::vector<ArtistRef>& artists) {
  std::string people;
  for (const ArtistRef& a : artists) people += std::string(people.empty() ? "" : ",") + "{\"wrapperType\":\"artist\",\"artistId\":" + std::to_string(a.id) + ",\"artistName\":" + Quote(a.name) + ",\"primaryGenreName\":" + Quote(a.genre) + "}";
  Answer("search?media=music&entity=song", Json(songs));
  Answer("search?media=music&entity=album", Json({}, albums));
  Answer("search?media=music&entity=musicArtist", "{\"results\":[" + people + "]}");
}
void Web::Artist(int64_t id, const std::string& name, const std::vector<Song>& songs, const std::vector<Album>& albums) {
  const std::string number = std::to_string(id), rest = Json({}, albums).substr(12);
  Answer("entity=album&limit=100&id=" + number, "{\"results\":[{\"wrapperType\":\"artist\",\"artistId\":" + number + ",\"artistName\":" + Quote(name) + ",\"primaryGenreName\":\"Rock\",\"artistLinkUrl\":\"https://music.example/artist/" + number +
         "\"}" + (albums.empty() ? "" : ",") + rest);
  Answer("entity=song&limit=10&id=" + number, Json(songs));
}
void Web::Lyrics(const std::string& synced, const std::string& plain, bool instrumental) {
  Answer("lrclib.net/api/get", "{\"id\":1,\"trackName\":\"x\",\"artistName\":\"y\",\"duration\":180,\"instrumental\":" + std::string(instrumental ? "true" : "false") + ",\"plainLyrics\":" + Quote(plain) + ",\"syncedLyrics\":" + Quote(synced) + "}");
}

// --- The stage ---

namespace {

std::vector<fake::MusicTrack> Sounding() {
  std::vector<fake::MusicTrack> tracks = fake::Library();
  for (auto& t : tracks) { t.file = fake::AudioFile("ramp.flac"); t.type = "audio/flac"; }
  return tracks;
}

} // namespace

Stage::Stage(Set set) : music(Sounding()), screen((int)((float)set.width * set.scale), (int)((float)set.height * set.scale), set.scale), set_(set) {
  test::NewProfile();
  Settings settings = LoadSettings();
  if (set.server) {
    settings.libraryServer = music.Url();
    secrets::Set(secrets::kLibraryApiKey, music.key);
  }
  SaveSettings(settings);
  ui::Init(SOM_TEST_FONTS);
  ui::SetScale(set.scale);
  ui::SetStill(set.still);
  ui::SetAccent(look::AccentNamed("white"));
  type::Listen(&said_);
  ui::Listen(&controls_);
  Launch();
}

Stage::~Stage() {
  ui::Listen(nullptr);
  type::Listen(nullptr);
  window.reset();
  app.reset();
  async::Reset();
  artwork::Shutdown();
  ui::Shutdown();
}

void Stage::Launch() {
  window.reset();
  app.reset();
  async::Reset(); // nothing that waited for the last app may carry on
  artwork::Shutdown();
  // The pictures are drawn here, not sent for.
  artwork::Init(gpu::Device(), [](std::string url) { return Task<std::optional<std::string>>::Of(fake::CoverPicture(url.substr(0, url.rfind('/')), 100)); });
  AppModel::Outside outside;
  outside.speakers = fake::MakeSpeakers(heard);
  if (set_.project) outside.project = SupabaseConfig{accounts.Url(), "sb_publishable_fake"};
  else outside.project.reset();
  outside.catalog = web.Fetch();
  outside.lyrics = web.Fetch();
  outside.watchNetwork = false;
  app = std::make_unique<AppModel>(std::move(outside));
  artwork::SetCovers([this](std::string id, int size) { return app->musicServer.CoverArt(std::move(id), size); });
  app->onServerChanged = [] { artwork::ForgetCovers(); };
  ui::Host host;
  host.minimize = [this] { ++minimized; };
  host.toggleMaximize = [this] { ++maximized; };
  host.close = [this] { ++closed; };
  host.toggleFullScreen = [this] { async::Post([this] { window->ui.host.fullScreen ^= true; }); }; // as the window does it
  host.open = [this](const std::string& url) { opened.push_back(url); };
  window = std::make_unique<ui::Window>(*app, std::move(host));
  if (set_.signedIn && set_.project && app->account.GetState() != Account::State::SignedIn && !SignIn()) test::Fail(__FILE__, __LINE__, "couldn't sign in");
  Frame(2);
}

bool Stage::SignIn() {
  if (!test::Wait(app->account.SignIn(kEmail, "a-long-password"))) return false;
  return test::Until([&] { return app->playlists.IsLoaded(); });
}

void Stage::Frame(int count) {
  for (int i = 0; i < count; ++i) {
    async::RunReady();
    said_.clear();
    controls_.clear();
    screen.Frame([&] { artwork::BeginFrame(); window->Frame(); }, IM_COL32(12, 12, 16, 255), false);
  }
}

bool Stage::Until(const std::function<bool()>& done, double seconds) {
  const double end = async::Now() + seconds;
  for (;;) {
    Frame();
    if (done()) return true;
    if (async::Now() > end) return false;
    ::Sleep(1);
  }
}
void Stage::Rest(double seconds) { for (const double end = screen.time + seconds; screen.time < end;) Frame(); }

// --- What it says ---

int Stage::Count(const std::string& text, bool whole) const {
  int count = 0;
  const type::Said* last = nullptr;
  for (const type::Said& s : said_) {
    if (whole ? s.text != text : s.text.find(text) == std::string::npos) continue;
    if (!last || std::abs(last->at.x - s.at.x) + std::abs(last->at.y - s.at.y) > 4) ++count; // and not its shadow
    last = &s;
  }
  return count;
}
ui::Box Stage::Where(const std::string& text, int nth) const {
  std::vector<const type::Said*> found;
  for (const bool whole : {true, false}) {
    if (!found.empty()) break;
    for (const type::Said& s : said_) if (whole ? s.text == text : s.text.find(text) != std::string::npos) found.push_back(&s);
  }
  if (found.empty() || nth >= (int)found.size()) {
    test::Fail(__FILE__, __LINE__, "nothing says \"" + text + "\". It says: " + Everything());
    return {-1000, -1000, 1, 1};
  }
  const type::Said& s = *found[nth < 0 ? found.size() - 1 : (size_t)nth];
  return {s.at.x, s.at.y, s.size.x, s.size.y};
}
std::string Stage::Everything() const {
  std::string out;
  for (const type::Said& s : said_) out += (out.empty() ? "" : " | ") + s.text;
  return out;
}

// --- Doing things ---

bool Stage::Has(const std::string& control) const { return std::ranges::any_of(controls_, [&](const ui::Named& n) { return n.id == control && n.enabled; }); }
ui::Box Stage::Control(const std::string& control, int nth) const {
  std::vector<ui::Box> found;
  for (const ui::Named& n : controls_) if (n.id == control && n.enabled) found.push_back(n.box);
  if (nth < 0) nth += (int)found.size();
  if (nth >= 0 && nth < (int)found.size()) return found[(size_t)nth];
  std::string all;
  for (const ui::Named& n : controls_) all += (all.empty() ? "" : " | ") + n.id + (n.enabled ? "" : " (off)");
  test::Fail(__FILE__, __LINE__, "there is no \"" + control + "\" to press. There is: " + all);
  return {-1000, -1000, 1, 1};
}
void Stage::Press(const std::string& control, int nth) { ClickAt(Middle(Control(control, nth))); }

void Stage::MoveTo(ImVec2 at) {
  ImGui::GetIO().AddMousePosEvent(at.x, at.y);
  Frame(2);
}
void Stage::ClickAt(ImVec2 at, int button) {
  MoveTo(at);
  Rest(0.1); // a menu that has only just opened takes no click
  ImGui::GetIO().AddMouseButtonEvent(button, true);
  Frame(2);
  ImGui::GetIO().AddMouseButtonEvent(button, false);
  Frame(3);
}
void Stage::Drag(ImVec2 from, ImVec2 to) {
  MoveTo(from);
  ImGui::GetIO().AddMouseButtonEvent(0, true);
  Frame(2);
  for (int i = 1; i <= 10; ++i) MoveTo({from.x + (to.x - from.x) * (float)i / 10, from.y + (to.y - from.y) * (float)i / 10});
  ImGui::GetIO().AddMouseButtonEvent(0, false);
  Frame(3);
}
void Stage::Wheel(ImVec2 at, float notches, bool sideways) {
  MoveTo(at);
  ImGui::GetIO().AddMouseWheelEvent(sideways ? notches : 0, sideways ? 0 : notches);
  Frame(3);
}
void Stage::Type(const std::string& text) {
  ImGui::GetIO().AddInputCharactersUTF8(text.c_str());
  Frame(3);
}
void Stage::Key(ImGuiKey key, ImGuiKey modifier) {
  ImGuiIO& io = ImGui::GetIO();
  for (const ImGuiKey one : {ImGuiMod_Ctrl, ImGuiMod_Shift, ImGuiMod_Alt}) if (modifier & one) io.AddKeyEvent(one, true);
  io.AddKeyEvent(key, true);
  Frame(2);
  io.AddKeyEvent(key, false);
  for (const ImGuiKey one : {ImGuiMod_Ctrl, ImGuiMod_Shift, ImGuiMod_Alt}) if (modifier & one) io.AddKeyEvent(one, false);
  Frame(2);
}

// --- Setting it up ---

std::vector<Song> Stage::FromCatalog(const std::string& album, int64_t id) const {
  std::vector<Song> out;
  for (const auto& t : fake::Library()) {
    if (t.album != album) continue;
    Song s;
    s.id = id * 100 + t.track;
    s.title = t.title;
    s.artist = t.artist;
    s.album = t.album;
    s.albumId = id;
    s.artistId = id * 10;
    s.trackNumber = t.track;
    s.durationMs = t.seconds * 1000;
    s.genre = t.genre;
    s.releaseDate = std::to_string(t.year) + "-05-01T00:00:00Z";
    s.artwork = "https://covers.example/" + std::to_string(id) + "/100x100bb.jpg";
    s.viewUrl = "https://music.example/song/" + std::to_string(s.id);
    out.push_back(std::move(s));
  }
  return out;
}

void Stage::Picture(const std::string& name) {
  wchar_t folder[MAX_PATH];
  if (!GetEnvironmentVariableW(L"SOM_PICTURES", folder, MAX_PATH)) return;
  Until([] { return !artwork::Animating(); }, 1);
  said_.clear();
  controls_.clear();
  screen.Frame([&] { artwork::BeginFrame(); window->Frame(); });
  screen.Read().Save(std::wstring(folder) + L"\\" + Widen(name) + L".png");
}

Song Elsewhere(int64_t id, const std::string& title) {
  Song s;
  s.id = id;
  s.title = title;
  s.artist = "Nobody Here";
  s.artistId = 990;
  s.album = title + " (Single)";
  s.albumId = id * 10;
  s.durationMs = 200'000;
  s.artwork = "https://covers.example/" + std::to_string(id) + "/100x100bb.jpg";
  s.viewUrl = "https://music.example/song/" + std::to_string(id);
  return s;
}
Album AlbumOf(const Song& song) {
  Album a;
  a.id = song.albumId;
  a.title = song.album;
  a.artist = song.artist;
  a.artistId = song.artistId;
  a.artwork = song.artwork;
  a.genre = song.genre;
  a.releaseDate = song.releaseDate;
  a.trackCount = 1;
  a.viewUrl = "https://music.example/album/" + std::to_string(a.id);
  return a;
}

} // namespace stage
