#include "playlist.h"
#include <windows.h>
#include <objbase.h>
#include <algorithm>
#include <cmath>
#include <set>
#include "text.h"

namespace som {

Uuid Uuid::New() {
  GUID g{};
  CoCreateGuid(&g);
  Uuid u;
  const uint8_t head[] = {(uint8_t)(g.Data1 >> 24), (uint8_t)(g.Data1 >> 16), (uint8_t)(g.Data1 >> 8), (uint8_t)g.Data1,
                          (uint8_t)(g.Data2 >> 8), (uint8_t)g.Data2, (uint8_t)(g.Data3 >> 8), (uint8_t)g.Data3};
  std::copy(std::begin(head), std::end(head), u.bytes.begin());
  std::copy(std::begin(g.Data4), std::end(g.Data4), u.bytes.begin() + 8);
  return u;
}

std::optional<Uuid> Uuid::Parse(std::string_view s) {
  if (s.size() != 36) return std::nullopt;
  Uuid u;
  size_t digit = 0;
  for (size_t i = 0; i < 36; ++i) {
    const char c = s[i];
    if (i == 8 || i == 13 || i == 18 || i == 23) { if (c != '-') return std::nullopt; continue; }
    const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    if (v < 0) return std::nullopt;
    u.bytes[digit / 2] = (uint8_t)(u.bytes[digit / 2] << 4 | v);
    ++digit;
  }
  return u;
}

static std::string Hex(const Uuid& u, const char* digits) {
  std::string out;
  for (size_t i = 0; i < 16; ++i) {
    if (i == 4 || i == 6 || i == 8 || i == 10) out += '-';
    out += digits[u.bytes[i] >> 4];
    out += digits[u.bytes[i] & 15];
  }
  return out;
}
std::string Uuid::Str() const { return Hex(*this, "0123456789ABCDEF"); }
std::string Uuid::Lower() const { return Hex(*this, "0123456789abcdef"); }

std::vector<Song> Playlist::Songs() const {
  std::vector<Song> out;
  for (const auto& e : entries) out.push_back(e.song);
  return out;
}

double Playlist::Duration() const {
  double total = 0;
  for (const auto& e : entries) total += e.song.Duration();
  return total;
}

bool Playlist::Contains(int64_t songId) const {
  return std::any_of(entries.begin(), entries.end(), [&](const PlaylistEntry& e) { return e.song.id == songId; });
}

std::vector<Song> Playlist::CoverSongs(const std::function<bool(const Song&)>& shown) const {
  std::set<int64_t> seen;
  std::vector<Song> covers;
  for (const auto& e : entries) {
    if (e.song.artwork.empty() || !shown(e.song) || !seen.insert(e.song.albumId).second) continue;
    covers.push_back(e.song);
    if (covers.size() == 4) break;
  }
  return covers;
}

std::optional<std::string> Playlist::CleanName(std::string_view raw) {
  const std::string trimmed = text::TrimLines(raw);
  if (trimmed.empty()) return std::nullopt;
  return text::Prefix(trimmed, kMaxName);
}

std::string Playlist::CleanDescription(std::string_view raw) { return text::Prefix(text::TrimLines(raw), kMaxDescription); }

Uuid PlaylistChange::PlaylistId() const {
  return std::visit([](const auto& c) {
    if constexpr (requires { c.playlist; }) return c.playlist;
    else return c.id;
  }, what);
}

void PlaylistChange::Apply(std::vector<Playlist>& playlists, Date now) const {
  const Uuid id = PlaylistId();
  const auto found = std::find_if(playlists.begin(), playlists.end(), [&](const Playlist& p) { return p.id == id; });
  if (const auto* create = std::get_if<Create>(&what)) {
    if (found == playlists.end()) playlists.push_back({id, create->name, create->description, create->at, create->at, {}});
    return;
  }
  if (found == playlists.end()) return;
  if (std::holds_alternative<Delete>(what)) { playlists.erase(found); return; }
  auto& entries = found->entries;
  if (const auto* rename = std::get_if<Rename>(&what)) {
    found->name = rename->name;
    found->description = rename->description;
  } else if (const auto* add = std::get_if<Add>(&what)) {
    std::set<Uuid> known;
    for (const auto& e : entries) known.insert(e.id);
    for (const auto& e : add->entries) if (!known.contains(e.id)) entries.push_back(e);
    std::stable_sort(entries.begin(), entries.end(), playlist_order::InOrder);
  } else if (const auto* remove = std::get_if<Remove>(&what)) {
    std::erase_if(entries, [&](const PlaylistEntry& e) { return std::find(remove->entries.begin(), remove->entries.end(), e.id) != remove->entries.end(); });
  } else if (const auto* move = std::get_if<Move>(&what)) {
    const auto entry = std::find_if(entries.begin(), entries.end(), [&](const PlaylistEntry& e) { return e.id == move->entry; });
    if (entry != entries.end()) {
      entry->position = move->position;
      std::stable_sort(entries.begin(), entries.end(), playlist_order::InOrder);
    }
  }
  found->updatedAt = std::max(found->updatedAt, now);
}

namespace playlist_order {

bool InOrder(const PlaylistEntry& a, const PlaylistEntry& b) { return a.position != b.position ? a.position < b.position : a.id < b.id; }

std::vector<double> Appending(size_t count, const std::vector<PlaylistEntry>& entries) {
  double last = 0;
  if (!entries.empty()) last = std::max_element(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.position < b.position; })->position;
  std::vector<double> out;
  for (size_t i = 1; i <= count; ++i) out.push_back(last + (double)i);
  return out;
}

std::vector<Moved> Moves(const std::vector<PlaylistEntry>& entries, const std::vector<int>& source, int destination) {
  const int count = (int)entries.size();
  std::set<int> valid;
  for (int i : source) if (i >= 0 && i < count) valid.insert(i);
  if (valid.empty() || destination < 0 || destination > count) return {};
  std::vector<const PlaylistEntry*> moved, order;
  for (int i : valid) moved.push_back(&entries[i]);
  for (int i = 0; i < count; ++i) if (!valid.contains(i)) order.push_back(&entries[i]);
  const int insertAt = destination - (int)std::count_if(valid.begin(), valid.end(), [&](int i) { return i < destination; });
  order.insert(order.begin() + insertAt, moved.begin(), moved.end());
  bool same = true;
  for (int i = 0; i < count; ++i) same = same && order[i] == &entries[i];
  if (same) return {};

  const int after = insertAt + (int)moved.size();
  const double room = (double)moved.size() + 1;
  const double low = insertAt > 0 ? order[insertAt - 1]->position : (after < count ? order[after]->position : 1) - room;
  const double high = after < count ? order[after]->position : low + room;
  const double step = (high - low) / room;
  std::vector<Moved> out;
  if (step > kMinimumGap && std::isfinite(step)) {
    for (size_t i = 0; i < moved.size(); ++i) out.push_back({moved[i]->id, low + step * (double)(i + 1)});
    return out;
  }
  for (int i = 0; i < count; ++i) // no room left between the neighbours: number them all afresh
    if (order[i]->position != i + 1.0) out.push_back({order[i]->id, i + 1.0});
  return out;
}

} // namespace playlist_order
} // namespace som
