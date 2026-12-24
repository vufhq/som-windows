#pragma once
#include "parts.h"

// What more than one page shows.
namespace som::ui {

// Goes between the parts of a page: nothing before the first, `gap` points before each of the others.
class Stack {
public:
  Stack(Flow& flow, float gap) : flow_(flow), gap_(gap) {}
  void Next() { if (!first_) flow_.Gap(gap_); first_ = false; }

private:
  Flow& flow_;
  const float gap_;
  bool first_ = true;
};

// Every album on the music server as a grid, or those whose title or artist has `filter` in it.
class ServerAlbumsGrid {
public:
  void Draw(Ui& ui, Flow& flow, const std::string& filter = {});

private:
  Rows rows_;
  Kept<std::vector<Album>, std::pair<int, std::string>> shown_;
};

// Every artist on it as rows, likewise.
class ServerArtistsList {
public:
  void Draw(Ui& ui, Flow& flow, const std::string& filter = {});

private:
  Rows rows_;
  Kept<std::vector<const ServerArtist*>, std::pair<int, std::string>> shown_;
};

std::string Summary(const ServerArtist& artist); // "3 albums · 41 songs"

std::unique_ptr<Page> MakeHomePage();
std::unique_ptr<Page> MakeExplorePage();
std::unique_ptr<Page> MakeSearchPage();
std::unique_ptr<Page> MakeLikedPage();
std::unique_ptr<Page> MakeRecentPage();
std::unique_ptr<Page> MakePlaylistsPage();
std::unique_ptr<Page> MakePlaylistPage(const Uuid& id);
std::unique_ptr<Page> MakeServerAlbumsPage();
std::unique_ptr<Page> MakeServerArtistsPage();
std::unique_ptr<Page> MakeGenrePage(const std::string& id);
std::unique_ptr<Page> MakeDecadePage(int year);
std::unique_ptr<Page> MakeAlbumPage(int64_t id);
std::unique_ptr<Page> MakeArtistPage(int64_t id);

// The account's picture and its menu, 30 across.
void AccountButton(Ui& ui, ImVec2 at);
// The sign-in screen, and what a build without an account service says instead.
class SignIn {
public:
  void Draw(Ui& ui, const Box& view);

private:
  struct State; // outlives the screen while an answer is on its way
  std::shared_ptr<State> state_;
  Scrolled scroll_, chips_;
  Eased invite_{0};
  float content_ = 0;
  int focus_ = 0;
};
void AccountUnavailable(Ui& ui, const Box& view);

} // namespace som::ui
