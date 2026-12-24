#pragma once
#include <memory>
#include <string>
#include <vector>
#include "pages.h"
#include "screens.h"

namespace som::ui {

// Everything in the window: the sidebar, the page with its toolbar, the player bar, what floats over them, and
// the sign-in screen in place of it all until there is an account.
class Window {
public:
  Window(AppModel& app, Host host);
  ~Window();

  // Lays out and draws one frame, between ImGui's NewFrame and Render.
  void Frame();
  // Where the window can be dragged by, less what does something there, as of the last frame.
  struct Grip { Box band; std::vector<Box> holes; };
  const Grip& GetGrip() const { return grip_; }
  const Page& GetPage() const { return *pages_.back(); } // the one in front
  void Closing(); // the window is about to go: saves what there is to save

  Ui ui;

private:
  // A song that couldn't play, for six seconds, and short confirmations such as "Added to Night drive".
  class Notices {
  public:
    explicit Notices(const AppModel& app) : error_(app.player.ErrorSerial()), notice_(app.GetNotice().serial) {}
    void Draw(const AppModel& app, const Box& window);

  private:
    void Show(const std::string& text, double seconds);
    int error_, notice_;
    std::string message_;
    double until_ = -1;
    Eased shown_{0};
  };

  void Gate(const Box& window);
  void Main(const Box& window);
  void SyncPages();
  void Sidebar(const Box& box);
  void SidebarHead(const Box& box);
  bool SidebarRow(const char* id, const Box& box, const std::string& title, bool chosen, const std::function<void(const Box&)>& icon);
  void UpdateNotice(const Box& box);
  void ShowPage(const Box& detail);
  void Toolbar(const Box& detail);
  void MenuButton(float x);
  void WindowButtons(const Box& window);
  void Sheets(const Box& window);

  AppModel& app_;
  std::vector<std::unique_ptr<Page>> pages_; // the section's own, then each opened from the one before
  std::vector<Route> routes_;                // what those were opened with
  int visit_ = -1;

  SignIn signIn_;
  PlayerBar bar_;
  SidePanel panel_;
  FullPlayer full_;
  SettingsPanel settings_;
  Notices notices_;

  Account::State account_;
  Eased veil_{0};       // over the window as it changes between signing in and the rest
  float sidebar_ = 220; // points
  bool sidebarOpen_ = true;
  float sidebarContent_ = 0;
  Scrolled sidebarScroll_;
  Eased sidebarShown_{1}, panelShown_{0}, fullShown_{0}, settingsShown_{0};
  Grip grip_;
};

} // namespace som::ui
