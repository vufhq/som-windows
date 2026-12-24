#pragma once
#include <memory>
#include <string>
#include <vector>
#include "app_model.h"
#include "fake_account.h"
#include "fake_music.h"
#include "fake_speakers.h"
#include "fixtures.h"
#include "offscreen.h"
#include "type.h"
#include "ui/window.h"

// The whole interface without a window: on a music server, an account service and a catalog that are all on this
// PC, with everything it says and everything that can be pressed written down after each frame.
namespace stage {

inline constexpr const char* kEmail = "listener@example.com";

// Apple's catalog and LRCLIB. An address nothing has been said about never answers, so what asked for it stays
// loading.
class Web {
public:
  // For every address with `part` in it, those already waiting too. The latest word on it counts.
  void Answer(const std::string& part, const std::string& body, int status = 200);
  void Fail(const std::string& part) { Answer(part, "", 0); }
  int Asked(const std::string& part) const;
  std::function<som::Task<som::net::Response>(std::string, som::CancelToken)> Fetch();

  // Their answers for these songs and albums.
  void Chart(const std::vector<som::Song>& songs, const std::vector<som::Album>& albums);
  void Search(const std::vector<som::Song>& songs, const std::vector<som::Album>& albums, const std::vector<som::ArtistRef>& artists);
  void Artist(int64_t id, const std::string& name, const std::vector<som::Song>& songs, const std::vector<som::Album>& albums);
  void Lyrics(const std::string& synced, const std::string& plain, bool instrumental = false);
  static std::string Json(const std::vector<som::Song>& songs, const std::vector<som::Album>& albums = {});

private:
  struct Told { std::string part, body; int status; };
  struct Waiting { std::string url; som::async::Promise<som::net::Response> answer; };
  const Told* Find(const std::string& url) const;
  std::vector<Told> told_;
  std::vector<Waiting> waiting_;
  std::vector<std::string> asked_;
};

struct Set {
  int width = 1180, height = 780; // points
  float scale = 1;
  bool still = true;   // as with Windows' "Animation effects" off, so nothing has to be waited for
  bool signedIn = true;
  bool project = true; // false: a build without config/supabase.conf
  bool server = true;  // false: no music server in Settings
};

class Stage {
public:
  explicit Stage(Set set = {});
  ~Stage();
  Stage(const Stage&) = delete;

  fake::MusicServer music;
  fake::AccountServer accounts;
  Web web;
  std::shared_ptr<fake::Heard> heard = std::make_shared<fake::Heard>();
  offscreen::Screen screen;
  std::unique_ptr<som::AppModel> app;
  std::unique_ptr<som::ui::Window> window;
  std::vector<std::string> opened; // in the browser
  int minimized = 0, maximized = 0, closed = 0;

  som::ui::Ui& Ui() { return window->ui; }
  som::Shell& Shell() { return window->ui.shell; }

  void Frame(int count = 1);
  // Frames until it is so, or false after a few seconds.
  bool Until(const std::function<bool()>& done, double seconds = 10);
  bool UntilSays(const std::string& text) { return Until([&] { return Says(text); }); }
  void Rest(double seconds); // this much later, by the interface's own clock

  // --- What it says ---
  bool Says(const std::string& text) const { return Count(text, false) > 0; }
  bool Shows(const std::string& text) const { return Count(text, true) > 0; } // as a piece of text of its own
  int Count(const std::string& text, bool whole = true) const;
  // Where, for the last of them drawn; or the `nth`.
  som::ui::Box Where(const std::string& text, int nth = -1) const;
  const std::vector<som::type::Said>& Said() const { return said_; }
  std::string Everything() const;

  // --- Doing things ---
  void Click(const std::string& text, int nth = -1) { ClickAt(Middle(Where(text, nth))); }
  void RightClick(const std::string& text, int nth = -1) { ClickAt(Middle(Where(text, nth)), 1); }
  void Press(const std::string& control, int nth = 0); // by the name the code gives it; -1 is the last
  bool Has(const std::string& control) const;          // and it can be pressed
  som::ui::Box Control(const std::string& control, int nth = 0) const;
  void ClickAt(ImVec2 at, int button = 0);
  void MoveTo(ImVec2 at);
  void Drag(ImVec2 from, ImVec2 to);
  void Wheel(ImVec2 at, float notches, bool sideways = false);
  void Type(const std::string& text);
  void Key(ImGuiKey key, ImGuiKey modifier = ImGuiKey_None);
  static ImVec2 Middle(const som::ui::Box& box) { return box.Center(); }

  // --- Setting it up ---
  void Launch(); // again, on the same profile
  bool SignIn();
  bool SongsArrived() { return Until([&] { return app->serverIndex.GetState() == som::ServerIndex::State::Idle && !app->serverIndex.Albums().empty(); }); }
  // The server's songs of an album, as the catalog's own would be: with an ID of Apple's and a link.
  std::vector<som::Song> FromCatalog(const std::string& album, int64_t id) const;

  // Saves what it looks like now as <SOM_PICTURES>\<name>.png, when that is set.
  void Picture(const std::string& name);

private:
  const Set set_;
  std::vector<som::type::Said> said_;
  std::vector<som::ui::Named> controls_;
};

// A song that no server here has.
som::Song Elsewhere(int64_t id, const std::string& title);
som::Album AlbumOf(const som::Song& song);

} // namespace stage
