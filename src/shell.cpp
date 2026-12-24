#include "shell.h"
#include "playlist_store.h"

namespace som {

const char* Shell::Section::Title() const {
  switch (kind) {
  case Kind::Home: return "Home";
  case Kind::Explore: return "Explore";
  case Kind::Search: return "Search";
  case Kind::Liked: return "Liked Songs";
  case Kind::Recent: return "Recently Played";
  case Kind::Albums: return "Albums";
  case Kind::Artists: return "Artists";
  case Kind::Playlist: return "Playlist";
  }
  return "";
}

void Shell::Show(const Section& section) {
  if (section == section_) return;
  section_ = section;
  forward_.clear();
  ++visit_;
}

const std::vector<Route>& Shell::Path() const {
  static const std::vector<Route> none;
  const auto at = paths_.find(section_);
  return at == paths_.end() ? none : at->second;
}

void Shell::Push(Route route) {
  paths_[section_].push_back(std::move(route));
  forward_.clear();
}

void Shell::Back() {
  if (!CanGoBack()) return;
  std::vector<Route>& path = paths_[section_];
  forward_.push_back(std::move(path.back()));
  path.pop_back();
}

void Shell::Forward() {
  if (forward_.empty()) return;
  paths_[section_].push_back(std::move(forward_.back()));
  forward_.pop_back();
}

void Shell::Toggle(Panel target) {
  if (panelOpen && panel == target) panelOpen = false;
  else {
    panel = target;
    panelOpen = true;
  }
}

void Shell::PlaylistsChanged(const PlaylistStore& playlists) {
  if (section_.kind == Section::Kind::Playlist && playlists.IsLoaded() && !playlists.Find(section_.playlist)) Show(Section::Kind::Home);
}

} // namespace som
