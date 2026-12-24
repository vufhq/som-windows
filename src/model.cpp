#include "model.h"
#include <algorithm>
#include <climits>
#include "json.h"

namespace som {
namespace {
int Whole(const json::Value& v, int fallback = 0) { return (int)std::clamp<int64_t>(v.Int(fallback), INT_MIN, INT_MAX); }
}

bool ParseSong(const json::Value& v, Song& s) {
  const std::string kind = v["kind"].Str();
  if (!kind.empty() && kind != "song") return false;
  s.id = v["trackId"].Int();
  s.title = v["trackName"].Str();
  s.artist = v["artistName"].Str();
  s.album = v["collectionName"].Str();
  s.artistId = v["artistId"].Int();
  s.albumId = v["collectionId"].Int();
  s.trackNumber = Whole(v["trackNumber"]);
  s.discNumber = std::max(1, Whole(v["discNumber"], 1));
  s.discCount = std::max(1, Whole(v["discCount"], 1));
  s.durationMs = Whole(v["trackTimeMillis"]);
  s.artwork = v["artworkUrl100"].Str();
  s.genre = v["primaryGenreName"].Str();
  s.releaseDate = v["releaseDate"].Str();
  s.viewUrl = v["trackViewUrl"].Str();
  s.explicit_ = v["trackExplicitness"].Str() == "explicit";
  return s.id != 0 && !s.title.empty();
}

bool ParseAlbum(const json::Value& v, Album& a) {
  a.id = v["collectionId"].Int();
  a.title = v["collectionName"].Str();
  a.artist = v["artistName"].Str();
  a.artistId = v["artistId"].Int();
  a.artwork = v["artworkUrl100"].Str();
  a.genre = v["primaryGenreName"].Str();
  a.releaseDate = v["releaseDate"].Str();
  a.copyright = v["copyright"].Str();
  a.viewUrl = v["collectionViewUrl"].Str();
  a.trackCount = Whole(v["trackCount"]);
  a.explicit_ = v["collectionExplicitness"].Str() == "explicit";
  return a.id != 0 && !a.title.empty();
}

bool ParseArtist(const json::Value& v, ArtistRef& a) {
  a.id = v["artistId"].Int();
  a.name = v["artistName"].Str();
  a.genre = v["primaryGenreName"].Str();
  return a.id != 0 && !a.name.empty();
}

json::Value SongValue(const Song& s) {
  json::Value v = json::Value::Object();
  v.Set("wrapperType", "track").Set("kind", "song");
  v.Set("trackId", s.id).Set("trackName", s.title).Set("artistName", s.artist).Set("artistId", s.artistId);
  v.Set("collectionName", s.album).Set("collectionId", s.albumId);
  v.Set("trackNumber", s.trackNumber).Set("discNumber", s.discNumber).Set("discCount", s.discCount);
  v.Set("trackTimeMillis", s.durationMs).Set("artworkUrl100", s.artwork).Set("primaryGenreName", s.genre);
  v.Set("releaseDate", s.releaseDate).Set("trackViewUrl", s.viewUrl);
  if (s.explicit_) v.Set("trackExplicitness", "explicit");
  return v;
}

std::vector<Song> ParseSongs(const json::Value& list) {
  std::vector<Song> out;
  for (const json::Value& item : list.Items()) {
    Song s;
    if (ParseSong(item, s)) out.push_back(std::move(s));
  }
  return out;
}

json::Value SongsValue(const std::vector<Song>& songs) {
  json::Value list = json::Value::Array();
  for (const Song& s : songs) list.Push(SongValue(s));
  return list;
}

} // namespace som
