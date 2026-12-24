#include "test.h"
#include <algorithm>
#include <cmath>
#include <set>
#include "fixtures.h"
#include "playlist.h"

using namespace som;
using playlist_order::Moved;
using playlist_order::Moves;

static std::vector<PlaylistEntry> Entries(const std::vector<double>& positions) {
  std::vector<PlaylistEntry> out;
  for (double p : positions) out.push_back({Uuid::New(), p, fixtures::MakeSong((int64_t)out.size() + 1), 0});
  return out;
}

static std::vector<Uuid> Reordered(std::vector<PlaylistEntry> list, const std::vector<Moved>& moves) {
  for (const Moved& m : moves) std::find_if(list.begin(), list.end(), [&](const auto& e) { return e.id == m.id; })->position = m.position;
  std::stable_sort(list.begin(), list.end(), playlist_order::InOrder);
  std::vector<Uuid> out;
  for (const auto& e : list) out.push_back(e.id);
  return out;
}

static std::vector<Uuid> Expected(const std::vector<PlaylistEntry>& list, std::vector<int> source, int destination) {
  std::vector<Uuid> moved, rest;
  int before = 0;
  for (int i = 0; i < (int)list.size(); ++i) {
    const bool picked = std::find(source.begin(), source.end(), i) != source.end();
    (picked ? moved : rest).push_back(list[i].id);
    if (picked && i < destination) ++before;
  }
  rest.insert(rest.begin() + (destination - before), moved.begin(), moved.end());
  return rest;
}

TEST(playlist_order, MovesRewriteOnlyTheMovedEntries) {
  const auto list = Entries({1, 2, 3, 4, 5});
  const std::vector<std::pair<std::vector<int>, int>> cases = {{{4}, 0}, {{0}, 5}, {{1}, 3}, {{0, 2}, 5}, {{3, 4}, 1}, {{2}, 2}};
  for (const auto& [source, destination] : cases) {
    const auto moves = Moves(list, source, destination);
    const auto expected = Expected(list, source, destination);
    CHECK(Reordered(list, moves) == expected);
    if (expected == Reordered(list, {})) { CHECK(moves.empty()); continue; }
    std::set<Uuid> changed, asked;
    for (const Moved& m : moves) changed.insert(m.id);
    for (int i : source) asked.insert(list[i].id);
    CHECK(changed == asked);
  }
}

TEST(playlist_order, ACrowdedGapRenumbersEveryEntry) {
  const auto list = Entries({1, 1 + 1e-10, 1 + 2e-10, 2});
  const auto moves = Moves(list, {3}, 1);
  CHECK(Reordered(list, moves) == Expected(list, {3}, 1));
  std::set<Uuid> changed;
  for (const Moved& m : moves) { CHECK_EQ(m.position, std::round(m.position)); changed.insert(m.id); }
  CHECK(changed == (std::set<Uuid>{list[1].id, list[2].id}));
}

TEST(playlist_order, OutOfRangeMovesChangeNothing) {
  const auto list = Entries({1, 2});
  CHECK(Moves(list, {5}, 0).empty() && Moves(list, {0}, 9).empty() && Moves({}, {0}, 0).empty());
}

TEST(playlist_order, EditsApplyAndTheOnesThatNoLongerFitDoNothing) {
  std::vector<Playlist> lists;
  const Uuid id = Uuid::New();
  const PlaylistChange create{PlaylistChange::Create{id, "Mix", "", 100}};
  create.Apply(lists, 100);
  create.Apply(lists, 100); // twice changes nothing
  REQUIRE(lists.size() == 1);
  auto entries = Entries({2, 1});
  PlaylistChange{PlaylistChange::Add{id, entries}}.Apply(lists, 200);
  PlaylistChange{PlaylistChange::Add{id, entries}}.Apply(lists, 200);
  CHECK(lists[0].entries.size() == 2 && lists[0].entries[0].id == entries[1].id && lists[0].updatedAt == 200);
  PlaylistChange{PlaylistChange::Move{id, entries[1].id, 9}}.Apply(lists, 150);
  CHECK(lists[0].entries[0].id == entries[0].id && lists[0].updatedAt == 200);
  PlaylistChange{PlaylistChange::Rename{id, "New", "words"}}.Apply(lists, 300);
  CHECK(lists[0].name == "New" && lists[0].description == "words");
  PlaylistChange{PlaylistChange::Remove{id, {entries[0].id}}}.Apply(lists, 300);
  CHECK_EQ(lists[0].entries.size(), size_t(1));
  PlaylistChange{PlaylistChange::Delete{Uuid::New()}}.Apply(lists, 300);
  CHECK_EQ(lists.size(), size_t(1));
  PlaylistChange{PlaylistChange::Delete{id}}.Apply(lists, 300);
  CHECK(lists.empty());
}

TEST(playlist_order, NamesFitTheServersLimits) {
  CHECK(!Playlist::CleanName(" \n ").has_value());
  CHECK_EQ(Playlist::CleanName("  Road trip\n").value_or(""), std::string("Road trip"));
  std::string family;
  for (int i = 0; i < 101; ++i) family += "👨‍👩‍👧";
  CHECK_EQ(Playlist::CleanName(family).value_or("").size(), family.size() / 101 * 100);
  CHECK_EQ(Playlist::CleanDescription(std::string(400, 'a')).size(), size_t(300));
}

TEST(playlist_order, UuidsReadAndWriteAsSwiftDoes) {
  const std::string text = "E621E1F8-C36C-495A-93FC-0C247A3E6E5F";
  const auto id = Uuid::Parse(text);
  REQUIRE(id.has_value());
  CHECK_EQ(id->Str(), text);
  CHECK_EQ(id->Lower(), std::string("e621e1f8-c36c-495a-93fc-0c247a3e6e5f"));
  CHECK(Uuid::Parse(id->Lower()) == id);
  CHECK(!Uuid::Parse("E621E1F8-C36C-495A-93FC-0C247A3E6E5") && !Uuid::Parse("E621E1F8xC36C-495A-93FC-0C247A3E6E5F"));
  CHECK(Uuid::New() != Uuid::New());
}

TEST(playlist_order, CoversComeFromDifferentAlbums) {
  Playlist p;
  p.entries = Entries({1, 2, 3, 4, 5, 6, 7});
  const int64_t albums[] = {1, 1, 2, 3, 4, 5, 6};
  for (size_t i = 0; i < p.entries.size(); ++i) { p.entries[i].song.albumId = albums[i]; p.entries[i].song.artwork = i == 2 ? "" : "https://x/100x100bb.jpg"; }
  const auto covers = p.CoverSongs([](const Song& s) { return s.albumId != 3; });
  CHECK_EQ(fixtures::Ids(covers), (std::vector<int64_t>{1, 5, 6, 7}));
}
