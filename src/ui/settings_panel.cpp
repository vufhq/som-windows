#include <algorithm>
#include "../dates.h"
#include "../format.h"
#include "../secrets.h"
#include "../text.h"
#include "../update.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "screens.h"

namespace som::ui {

using namespace look;

namespace {

constexpr float kInset = 14;

// A group of settings: its name, a rounded card with a row for each, and a note under it.
class Card {
public:
  Card(Flow& flow, const char* title) : page_(flow) {
    flow.Gap(20);
    Text({flow.x + S(4), flow.y}, Ink(ink::kStrong), title, Sys(13, Weight::Semibold));
    flow.y += Snap(type::LineHeight(Sys(13)) + S(8));
    from_ = flow.y;
    inside = {flow.x + S(kInset), flow.y, flow.w - S(kInset) * 2};
    layers_.Split(Dl(), 2);
    layers_.SetCurrentChannel(Dl(), 1);
  }
  ~Card() {
    page_.y = inside.y;
    layers_.SetCurrentChannel(Dl(), 0);
    const Box box{page_.x, from_, page_.w, page_.y - from_};
    Fill(box, Ink(0.05f), S(10));
    Border(box, Ink(0.05f), S(10));
    layers_.Merge(Dl());
  }
  Card(const Card&) = delete;

  // Room for a row of its own, with a line above all but the first.
  Box Row(float height) {
    if (rows_++ > 0) Hairline(inside.x, inside.y, inside.w);
    const Box row = inside.Take(Snap(height + S(20)));
    return row.Inset(0, S(10));
  }
  Flow inside;

private:
  Flow& page_;
  float from_;
  int rows_ = 0;
  ImDrawListSplitter layers_;
};

void Note(Flow& flow, const char* text) {
  flow.Gap(8);
  Flow words{flow.x + S(4), flow.y, flow.w - S(8)};
  Paragraph(words, Ink(ink::kSecondary), text, Sys(11.5f, Weight::Regular, 0));
  flow.y = words.y;
}

// A symbol and words beside it, over as many lines as they take. Returns how high that is; draws only when `at`
// is given.
float Label(const ImVec2* at, Icon icon, const std::string& text, float width, ImU32 color) {
  const Style style = font::Detail(0);
  const float left = S(24);
  if (!at) return Measure(text, style, width - left).y;
  Symbol(icon, {at->x + S(8), at->y + type::LineHeight(style) / 2}, 13, color);
  return Text({at->x + left, at->y}, color, text, style, width - left).y;
}
void LabelRow(Card& card, Icon icon, const std::string& text, ImU32 color = Ink(ink::kSecondary)) {
  const ImVec2 at = card.Row(Label(nullptr, icon, text, card.inside.w, 0)).Min();
  Label(&at, icon, text, card.inside.w, color);
}
// Its name at the left, and what it is at the right until it is typed in.
FieldTouch FieldRow(const Box& row, const char* title, const char* hint, std::string& value, bool password = false) {
  const Style style = Sys(13);
  TextIn(row, Ink(ink::kStrong), title, style);
  const float left = Snap(Measure(title, style).x + S(16));
  return Field(title, {row.x + left, row.y - S(6), row.w - left, row.h + S(12)}, value, {.hint = hint, .password = password, .size = 13, .right = true});
}

} // namespace

struct SettingsPanel::Server {
  std::string home, away, key, accessId, accessSecret;
  enum class Test { Idle, Testing, Done } test = Test::Idle;
  std::optional<som::MusicServer::ConnectionResult> atHome, elsewhere;
  double changedAt = -1; // saved a moment after typing stops

  void Load(const AppModel& app) {
    home = app.settings.libraryServer;
    away = app.settings.libraryAwayServer;
    key = secrets::Get(secrets::kLibraryApiKey).value_or("");
    accessId = secrets::Get(secrets::kLibraryAccessId).value_or("");
    accessSecret = secrets::Get(secrets::kLibraryAccessSecret).value_or("");
  }
  void Save(AppModel& app) {
    changedAt = -1;
    bool addresses = false, secret = false;
    const auto setting = [&](std::string& kept, const std::string& typed) {
      if (const std::string now = text::Trim(typed); now != kept) { kept = now; addresses = true; }
    };
    const auto keep = [&](std::string_view name, const std::string& typed) {
      if (const std::string now = text::Trim(typed); now != secrets::Get(name).value_or("")) { secrets::Set(name, now); secret = true; }
    };
    setting(app.settings.libraryServer, home);
    setting(app.settings.libraryAwayServer, away);
    keep(secrets::kLibraryApiKey, key);
    keep(secrets::kLibraryAccessId, accessId);
    keep(secrets::kLibraryAccessSecret, accessSecret);
    if (addresses) app.SaveSettingsNow();
    if (addresses || secret) app.ApplyMusicServerSettings();
  }
  std::string Fields() const { return home + '\n' + away + '\n' + key + '\n' + accessId + '\n' + accessSecret; }
};

SettingsPanel::SettingsPanel() = default;
SettingsPanel::~SettingsPanel() = default;

void SettingsPanel::Closed(Ui& ui) {
  if (server_) server_->Save(ui.app);
  server_.reset();
  scroll_ = {};
  showHidden_ = false;
}

void SettingsPanel::Draw(Ui& ui, const Box& window) {
  const Box box = Box::Around({Snap(window.Center().x), Snap(window.Center().y)}, std::min(S(480), window.w - S(48)), std::min(S(660), window.h - S(48)));
  const float round = S(12), bar = S(44);
  Shadow(box, round, S(34), S(14), Black(0.55f));
  Fill(box, kBg, round);
  const Box view{box.x, box.y + bar, box.w, box.h - bar - S(2)};
  {
    const Clip clip(view);
    Flow flow{box.x + S(20), view.y - ScrollDown(scroll_, view, content_), box.w - S(40)};
    const float from = flow.y;
    Account(ui, flow);
    Recommendations(ui, flow);
    Accents(ui, flow);
    MusicServer(ui, flow);
    Updates(ui, flow);
    flow.Gap(24);
    content_ = flow.y - from;
    ScrollBar(scroll_, "bar", view, content_);
  }
  TextIn({box.x, box.y, box.w, bar}, Ink(1), "Settings", Aligned(Sys(13, Weight::Semibold), Align::Center));
  const Box close{box.Right() - S(8 + 28), box.y + S(8), S(28), S(28)};
  const Touch t = Press("close settings", close);
  if (t.hovered) Fill(close, Ink(0.1f), S(7));
  Symbol(Icon::Xmark, close.Center(), 12, Ink(ink::kBody * Dim(t)), Weight::Semibold);
  if (scroll_.at > 0) Hairline(box.x, box.y + bar, box.w);
  Border(box, Ink(0.12f), round);
  if (t || (ImGui::IsKeyPressed(ImGuiKey_Escape) && !ui.dialogs.IsOpen() && !ui.menus.IsOpen())) ui.settingsOpen = false;
}

void SettingsPanel::Account(Ui& ui, Flow& flow) {
  AppModel& app = ui.app;
  Card card(flow, "Account");
  {
    const Box row = card.Row(S(52));
    Avatar(app.account.User(), {row.x, row.y + S(4), S(44), S(44)});
    const Style name = Sys(16, Weight::Semibold), detail = Sys(13);
    const float x = row.x + S(58), room = row.w - S(58);
    const float y = Snap(row.Center().y - (type::LineHeight(name) + S(3) + type::LineHeight(detail)) / 2);
    const AuthUser* user = app.account.User();
    Text({x, y}, Ink(1), user ? user->email : "Not signed in", name, room);
    std::string status = Count((long long)app.playlists.Playlists().size(), "playlist") + " · ";
    switch (app.playlists.GetSync()) {
    case PlaylistStore::Sync::Syncing: status += "Syncing…"; break;
    case PlaylistStore::Sync::Offline: status += "Offline, changes will sync later"; break;
    case PlaylistStore::Sync::Failed: status += app.playlists.SyncMessage(); break;
    case PlaylistStore::Sync::Idle: status += app.playlists.UnsentCount() > 0 ? "Waiting to sync" : "Synced"; break;
    }
    Text({x, y + type::LineHeight(name) + S(3)}, Ink(ink::kSecondary), status, detail, room);
  }
  const Box row = card.Row(S(24));
  if (ui::Button("sign out", row.Min(), "Sign out", {.destructive = true, .height = 24}, app.account.User() != nullptr))
    ui.dialogs.Ask({"Sign out of som?",
                    app.playlists.UnsentCount() > 0 ? "Some playlist changes haven't synced yet. They'll be sent the next time you sign in on this device."
                                                    : "Your playlists stay in your account.",
                    "Sign out", [&ui] {
                      ui.settingsOpen = false;
                      async::Spawn([&app = ui.app]() -> Task<void> { co_await app.SignOut(); });
                    }});
}

void SettingsPanel::Recommendations(Ui& ui, Flow& flow) {
  AppModel& app = ui.app;
  {
    Card card(flow, "Recommendations");
    AutoplayToggle(ui, card.Row(S(36)));
    const auto& artists = app.blocklist.Artists();
    const auto& songs = app.blocklist.Songs();
    if (app.blocklist.Empty()) {
      constexpr const char* kNothing = "Nothing hidden. Use Not interested in a song's menu to leave a song or artist out.";
      const Style style = font::Detail(0);
      const Box row = card.Row(Measure(kNothing, style, card.inside.w).y);
      Text(row.Min(), Ink(ink::kSecondary), kNothing, style, row.w);
    } else {
      const Box row = card.Row(S(18));
      const Touch t = Press("hidden", row);
      if (t) showHidden_ = !showHidden_;
      Symbol(showHidden_ ? Icon::ChevronDown : Icon::ChevronRight, {row.x + S(5), row.Center().y}, 10, Ink(ink::kSecondary * Dim(t)), Weight::Semibold);
      TextIn({row.x + S(18), row.y, row.w - S(18), row.h}, Ink(ink::kStrong * Dim(t)), "Hidden from recommendations (" + std::to_string(artists.size() + songs.size()) + ")", Sys(13));
      std::function<void()> act;
      const auto hidden = [&](const Blocklist::Entry& entry, Icon icon, std::function<void()> unhide) {
        const Id scope(entry.id);
        const Box line = card.Row(S(18));
        const Style style = font::Detail();
        const float again = Measure("Show again", style).x;
        Symbol(icon, {line.x + S(26), line.Center().y}, 13, Ink(ink::kSecondary));
        TextIn({line.x + S(42), line.y, line.w - S(42 + 12) - again, line.h}, Ink(ink::kStrong), entry.name, Sys(13));
        if (Link("show again", {line.Right() - again, Snap(line.Center().y - type::LineHeight(style) / 2)}, "Show again", style, Accent())) act = std::move(unhide);
      };
      if (showHidden_) {
        for (const Blocklist::Entry& a : artists) hidden(a, Icon::Person, [&app, id = a.id] { app.blocklist.UnhideArtist(id); });
        for (const Blocklist::Entry& s : songs) hidden(s, Icon::Note, [&app, id = s.id] { app.blocklist.UnhideSong(id); });
      }
      if (act) act();
    }
    const Box row = card.Row(S(24));
    if (ui::Button("clear history", row.Min(), "Clear listening history", {.destructive = true, .height = 24}, !app.listening.Events().empty()))
      ui.dialogs.Ask({"Clear listening history?", "For you and autoplay forget which songs you skipped and heard out. Liked songs and Recently Played aren't affected.", "Clear",
                      [&app] {
                        app.listening.Clear();
                        app.forYou.RefreshIfNeeded(true);
                      }});
  }
  Note(flow, "som learns from what you like, keep in playlists, skip and hear out. That history stays on this device.");
}

void SettingsPanel::Accents(Ui& ui, Flow& flow) {
  {
    Card card(flow, "Accent colour");
    constexpr float kLeast = 52, kGap = 14;
    const Style style = font::Caption();
    const float cell = S(36 + 6) + type::LineHeight(style);
    const int columns = std::max(1, (int)((card.inside.w + S(kGap)) / S(kLeast + kGap)));
    const int rows = ((int)std::size(kAccents) + columns - 1) / columns;
    const float width = (card.inside.w - S(kGap) * (float)(columns - 1)) / (float)columns;
    const Box box = card.Row(S(12) + cell * (float)rows + S(kGap) * (float)(rows - 1));
    int i = 0;
    for (const look::Accent& accent : kAccents) {
      const Box place{box.x + (width + S(kGap)) * (float)(i % columns), box.y + S(6) + (cell + S(kGap)) * (float)(i / columns), width, cell};
      ++i;
      const bool chosen = ui.app.settings.accent == accent.id;
      const Touch t = Press(accent.id, place);
      const Group group;
      const Box dot{Snap(place.Center().x - S(18)), place.y, S(36), S(36)};
      Fill(dot, accent.Color(), dot.w / 2);
      Border(dot, Ink(0.2f), dot.w / 2);
      if (chosen) Symbol(Icon::Checkmark, dot.Center(), 14, accent.On(), Weight::Bold);
      Text({place.x, dot.Bottom() + S(6)}, Ink(chosen ? 1 : ink::kSecondary), accent.title, Aligned(style, Align::Center), place.w);
      group.Fade(Dim(t));
      if (t) {
        ui.app.settings.accent = accent.id;
        SetAccent(accent);
        ui.app.SaveSettingsNow();
      }
    }
  }
  Note(flow, "Used for the current song, likes, controls and highlights.");
}

void SettingsPanel::MusicServer(Ui& ui, Flow& flow) {
  using Kind = som::MusicServer::Route::Kind;
  using Result = som::MusicServer::ConnectionResult;
  AppModel& app = ui.app;
  if (!server_) {
    server_ = std::make_shared<Server>();
    server_->Load(app);
  }
  Server& s = *server_;
  const std::string before = s.Fields();
  bool save = false;
  // Said as soon as an address is typed that som won't use.
  const auto problem = [](const std::string& address, Kind kind) -> std::string {
    if (text::Trim(address).empty()) return {};
    const auto url = som::MusicServer::Configuration::BaseUrl(address, kind == Kind::Away ? "https" : "http");
    if (!url) return Result{Result::Kind::InvalidAddress}.Message();
    return som::MusicServer::NeedsSecureConnection(*url) ? Result{Result::Kind::InsecureAddress}.Message() : "";
  };
  {
    Card card(flow, "Your music server");
    const auto address = [&](const char* title, const char* hint, std::string& value, Kind kind) {
      const std::string wrong = problem(value, kind);
      const Box row = card.Row(S(18) + (wrong.empty() ? 0 : S(6) + Label(nullptr, Icon::LockWarning, wrong, card.inside.w, 0)));
      save |= FieldRow({row.x, row.y, row.w, S(18)}, title, hint, value).submitted;
      const ImVec2 under(row.x, row.y + S(24));
      if (!wrong.empty()) Label(&under, Icon::LockWarning, wrong, row.w, Ink(ink::kSecondary));
    };
    address("Home address", "http://192.168.1.2:4533", s.home, Kind::Home);
    address("Away address", "https://music.example.com", s.away, Kind::Away);
    save |= FieldRow(card.Row(S(18)), "API key", "", s.key, true).submitted;

    const std::string home = text::Trim(s.home), away = text::Trim(s.away);
    const bool testing = s.test == Server::Test::Testing;
    const Box row = card.Row(S(24));
    if (ui::Button("test", row.Min(), "Test connection", {.height = 24}, (!home.empty() || !away.empty()) && !text::Trim(s.key).empty() && !testing)) {
      s.Save(app);
      s.test = Server::Test::Testing;
      async::Spawn([&server = app.musicServer, state = server_, home, away]() -> Task<void> {
        const std::string tested = state->Fields();
        const auto access = som::MusicServer::AccessToken::Make(state->accessId, state->accessSecret);
        // Both at once.
        std::optional<Task<Result>> first, second;
        if (!home.empty()) first = server.Test(home, state->key, Kind::Home);
        if (!away.empty()) second = server.Test(away, state->key, Kind::Away, access);
        std::optional<Result> atHome, elsewhere;
        if (first) atHome = co_await *first;
        if (second) elsewhere = co_await *second;
        if (state->Fields() != tested) co_return; // only if the fields still say what was tested
        state->atHome = atHome;
        state->elsewhere = elsewhere;
        state->test = Server::Test::Done;
      });
    }
    if (testing) Spinner({row.Right() - S(9), row.Center().y}, 16);
    if (s.test == Server::Test::Done) {
      const auto result = [&](const char* title, const Result& r, bool atHome) {
        std::string message = std::string(title) + ": " + r.Message();
        if (atHome && r.kind == Result::Kind::Unreachable) message += " That's expected when you're away from home.";
        LabelRow(card, r.IsSuccess() ? Icon::CheckCircleFill : Icon::WarningFill, message, Ink(r.IsSuccess() ? ink::kBody : ink::kSecondary));
      };
      if (s.atHome) result("At home", *s.atHome, true);
      if (s.elsewhere) result("Away", *s.elsewhere, false);
    }

    // Which address songs come from right now, and why home can't be used if the firewall won't let som reach it.
    if (app.musicServer.IsSetUp()) {
      if (app.musicServer.LocalNetworkDenied())
        LabelRow(card, Icon::WifiWarning,
                 "som isn't allowed to reach devices on your network, so it can't use your home address. Allow som in Windows Security → Firewall & network protection → Allow an app through firewall.");
      else if (const auto& route = app.musicServer.CurrentRoute())
        LabelRow(card, route->kind == Kind::Home ? Icon::House : Icon::Globe, route->kind == Kind::Home ? "Playing from your home address" : "Playing from your away address");
    }

    // How many songs som knows are on the server, and a way to look again.
    if (ServerIndex& index = app.serverIndex; index.GetState() != ServerIndex::State::NotSetUp) {
      std::string summary;
      const auto count = index.Count();
      if (!count) summary = index.GetState() == ServerIndex::State::Syncing ? "Getting the list from your server…"
                          : index.GetState() == ServerIndex::State::Failed  ? "Couldn't get the list from your server. Songs are looked up on it one at a time when they play."
                                                                            : "Not fetched yet.";
      else {
        summary = Count(*count, "song");
        if (const auto at = index.SyncedAt()) {
          summary += ", checked " + format::Ago(dates::Now() - *at);
          WakeIn(30);
        }
        if (index.GetState() == ServerIndex::State::Failed) summary += ". The last check didn't finish.";
      }
      const Style title = Sys(13), detail = font::Detail(0);
      const ButtonLook look{.height = 24};
      const float refresh = ButtonWidth("Refresh", look), room = card.inside.w - refresh - S(12);
      const Box songs = card.Row(type::LineHeight(title) + S(3) + Measure(summary, detail, room).y);
      Text(songs.Min(), Ink(ink::kStrong), "Songs on your server", title);
      Text({songs.x, songs.y + type::LineHeight(title) + S(3)}, Ink(ink::kSecondary), summary, detail, room);
      if (index.GetState() == ServerIndex::State::Syncing) Spinner({songs.Right() - S(9), songs.y + S(12)}, 16);
      else if (ui::Button("refresh", {songs.Right() - refresh, songs.y}, "Refresh", look)) async::Spawn([&index] { return index.RefreshList(ServerIndex::Refresh::Full); });
    }
  }
  Note(flow, "som plays your Navidrome library, streaming each song from your server straight to this device. Songs that aren't on your server are greyed out. som uses the home "
             "address whenever it answers and the away address everywhere else, so you don't need Tailscale. The away address must start with https://. Create an API key in "
             "Navidrome under your user menu → Players & API keys.");
  {
    Card card(flow, "Cloudflare Access");
    save |= FieldRow(card.Row(S(18)), "Client ID", "Client ID", s.accessId).submitted;
    save |= FieldRow(card.Row(S(18)), "Client secret", "Client secret", s.accessSecret, true).submitted;
  }
  Note(flow, "Only if your away address is protected by Cloudflare Access. som sends this service token to the away address alone, with every request, and keeps it encrypted on this "
             "device.");

  if (s.Fields() != before) {
    s.test = Server::Test::Idle;
    s.changedAt = Now();
  }
  if (s.changedAt >= 0 && Now() - s.changedAt < 0.6) WakeIn(0.6 - (Now() - s.changedAt));
  else if (s.changedAt >= 0) save = true;
  if (save) s.Save(app);
}

void SettingsPanel::Updates(Ui& ui, Flow& flow) {
  Settings& settings = ui.app.settings;
  const bool available = update::Available();
  Card card(flow, "Updates");
  const Style title = Sys(13), detail = font::Detail();
  const auto two = [&](const Box& row, const char* first, const std::string& second) {
    Text(row.Min(), Ink(ink::kStrong), first, title, row.w);
    Text({row.x, row.y + type::LineHeight(title) + S(3)}, Ink(ink::kSecondary), second, detail, row.w);
  };
  const float height = type::LineHeight(title) + S(3) + type::LineHeight(detail);
  if (available) {
    const Box row = card.Row(height);
    two({row.x, row.y, row.w - S(50), row.h}, "Check for updates automatically", "Shortly after launch, then every six hours.");
    if (Switch("automatic updates", {row.Right() - S(38), Snap(row.Center().y - S(11))}, settings.autoUpdate)) {
      ui.app.SaveSettingsNow();
      update::SetAutomatic(settings.autoUpdate);
    }
  }
  const Box row = card.Row(height);
  std::string status = "Updates come with the installer. This copy wasn't installed.";
  if (available) {
    const std::string& version = update::AvailableVersion();
    switch (update::GetState()) {
    case update::State::Idle: status = "Not checked yet"; break;
    case update::State::Checking: status = "Checking for updates…"; break;
    case update::State::UpToDate: status = "som is up to date"; break;
    case update::State::Downloading: status = "Downloading som " + version + "…"; break;
    case update::State::Ready: status = "som " + version + " is ready"; break;
    case update::State::Failed: status = "Couldn't check for updates"; break;
    }
  }
  const char* label = update::GetState() == update::State::Ready ? "Restart" : "Check now";
  const ButtonLook look{.height = 24};
  const float width = available ? ButtonWidth(label, look) : 0;
  two({row.x, row.y, row.w - width - S(12), row.h}, "som " SOM_VERSION, status);
  if (!available) return;
  const bool busy = update::GetState() == update::State::Checking || update::GetState() == update::State::Downloading;
  if (ui::Button("update", {row.Right() - width, Snap(row.Center().y - S(12))}, label, look, !busy)) {
    if (update::GetState() == update::State::Ready) {
      update::RelaunchAfterInstall();
      ui.host.close();
    } else update::Check(true);
  }
}

} // namespace som::ui
