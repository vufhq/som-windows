#include <algorithm>
#include <unordered_set>
#include "../format.h"
#include "pages.h"

// A playlist: its cover and details, Play and Shuffle, then its songs on the music server, which can be reordered
// and removed. The rest are left out, with a note saying how many.
namespace som::ui {
namespace {

using namespace look;
namespace ly = look::layout;

class PlaylistPage : public Page {
public:
  explicit PlaylistPage(const Uuid& id) : id_(id) {}

  bool HasButton(Ui& ui) override { return ui.app.playlists.Find(id_) != nullptr; }
  void Button(Ui& ui, const Box& box) override {
    if (!IconButton("options", box.Center(), Icon::EllipsisCircle, {.size = 16, .opacity = 0.85f})) return;
    MenuItem rename, remove;
    rename.title = "Rename";
    rename.icon = Icon::Pencil;
    rename.act = [&ui, id = id_] { ui.dialogs.RenamePlaylist(ui.app, id); };
    remove.title = "Delete playlist";
    remove.icon = Icon::Trash;
    remove.destructive = true;
    remove.act = [&ui, id = id_] {
      ui.dialogs.DeletePlaylist(ui.app, id, [&ui] { ui.shell.Back(); }); // a playlist of the sidebar's closes by itself
    };
    ui.menus.Open({rename, remove}, box);
  }

  void Draw(Ui& ui, Flow& flow) override {
    AppModel& app = ui.app;
    const Playlist* playlist = app.playlists.Find(id_);
    if (!playlist) {
      flow.y += std::max(0.0f, (view.h - S(250)) / 2);
      return EmptyState(flow, Icon::NoteList, "Playlist not found", "It may have been deleted on another device.");
    }
    const std::vector<Song>& songs = ui.ShownOf(*playlist).songs;
    Header(ui, flow, *playlist, songs);
    if (playlist->entries.empty()) {
      flow.Gap(8);
      Quiet(flow, "Add songs from any song's menu: Add to playlist, then “" + playlist->name + "”.");
      return flow.Gap(8);
    }
    if (songs.empty()) {
      flow.Gap(8);
      NothingOnServer(ui, flow, "None of this playlist's songs are on your server.", true);
      return flow.Gap(8);
    }

    std::vector<const PlaylistEntry*> shown;
    for (const PlaylistEntry& entry : playlist->entries) if (app.player.IsPlayable(entry.song)) shown.push_back(&entry);
    int chosen = -1;
    Flow rows{flow.x - S(8), flow.y, flow.w + S(16)};
    rows_.Draw(rows, shown.size(), 0, S(64), [&](size_t i) { return SongRowHeight(shown[i]->song, rows.w, {}); }, [&](size_t i, const Box& box) {
      const Group group;
      const Touch t = SongRow(ui, box, shown[i]->song, i, {true, false, EntryRef{playlist->id, shown[i]->id}});
      if (reorder_.Row(i, box, t)) group.Fade(0.3f);
      if (t) chosen = (int)i;
    });
    const auto move = reorder_.End({rows.x, view.y, rows.w, view.h}, scroll, shown.size(), songs);
    flow.y = rows.y;
    if (shown.size() < playlist->entries.size()) {
      flow.Gap(8);
      HiddenSongs(flow, playlist->entries.size() - shown.size());
      flow.Gap(8);
    }
    if (move) {
      // Places count among the songs shown.
      std::unordered_set<Uuid> among;
      for (const PlaylistEntry* entry : shown) among.insert(entry->id);
      app.playlists.Move(id_, {move->from}, move->to, &among);
    } else if (chosen >= 0) app.player.PlayOrToggle(songs, chosen);
  }

private:
  static void Header(Ui& ui, Flow& flow, const Playlist& playlist, const std::vector<Song>& songs) {
    flow.Gap(8);
    const float side = S(ly::kPlaylistCover), x = flow.x + side + S(18), room = flow.w - side - S(18);
    const Style title = Sys(ly::kPageTitle, Weight::Bold, 3), words = font::Body(4), summary = font::Detail();
    float height = type::LineHeight(font::Caption()) + S(6) + Measure(playlist.name, title, room).y + S(6) + type::LineHeight(summary);
    if (!playlist.description.empty()) height += S(6) + Measure(playlist.description, words, room).y;
    const Box row = flow.Take(Snap(std::max(side, height)));
    const Box cover{row.x, row.Bottom() - side, side, side};
    Shadow(cover, S(radius::kCard), S(18), S(8), Black(0.4f));
    PlaylistArt(ui, playlist, cover, S(radius::kCard));
    float y = row.Bottom() - height;
    y += Text({x, y}, Ink(ink::kMuted), "PLAYLIST", font::Caption()).y + S(6);
    y += Text({x, y}, Ink(1), playlist.name, title, room).y + S(6);
    if (!playlist.description.empty()) y += Text({x, y}, Ink(ink::kSecondary), playlist.description, words, room).y + S(6);
    Text({x, y}, Ink(ink::kFaint), format::Summary(songs), summary, room);
    if (!songs.empty()) {
      flow.Gap(16);
      PlayAndShuffle(ui, flow, songs);
    }
    flow.Gap(12);
  }

  const Uuid id_;
  Rows rows_;
  Reorder reorder_;
};

} // namespace

std::unique_ptr<Page> MakePlaylistPage(const Uuid& id) { return std::make_unique<PlaylistPage>(id); }

} // namespace som::ui
