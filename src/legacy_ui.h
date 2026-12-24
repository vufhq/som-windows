#pragma once
#include <memory>
#include "catalog.h"
#include "library.h"

// The 0.5 interface's view of the new services, until its screens are rebuilt.
namespace som {

using LyricsPage = Lyrics::Page;

namespace catalog {
inline std::unique_ptr<Catalog> g_catalog;
inline std::unique_ptr<Lyrics> g_lyrics;
inline void Init() { g_catalog = std::make_unique<Catalog>(); g_lyrics = std::make_unique<Lyrics>(); }
inline const std::string& CountryName() { return g_catalog->CountryName(); }
inline void Search(const std::string& q) { g_catalog->PerformSearch(q); }
inline void RetrySearch() { g_catalog->RetrySearch(); }
inline const SearchPage& GetSearch() { return g_catalog->Search(); }
inline const AlbumPage& GetAlbum(int64_t id) { g_catalog->LoadAlbumIfNeeded(id); return g_catalog->AlbumFor(id); }
inline void RetryAlbum(int64_t id) { g_catalog->RetryAlbum(id); }
inline const ArtistPage& GetArtist(int64_t id) { g_catalog->LoadArtistIfNeeded(id); return g_catalog->ArtistFor(id); }
inline void RetryArtist(int64_t id) { g_catalog->RetryArtist(id); }
inline const LyricsPage& GetLyrics(const Song& s) { g_lyrics->LoadFor(s); return g_lyrics->For(s.id); }
inline void RetryLyrics(const Song& s) { g_lyrics->LoadFor(s, true); }
inline int ActiveLyricLine(const std::vector<LyricLine>& lines, double seconds) { return lyrics::ActiveIndex(lines, seconds); }
inline const Charts& GetTop() { g_catalog->LoadTopIfNeeded(); return g_catalog->Top(); }
inline void RetryTop() { g_catalog->RetryTop(); }
} // namespace catalog

namespace library {
inline std::unique_ptr<MusicLibrary> g_library;
inline void Load() { g_library = std::make_unique<MusicLibrary>(); }
inline const std::vector<Song>& Liked() { return g_library->Liked(); }
inline const std::vector<Song>& Recent() { return g_library->Recent(); }
inline std::vector<Album> RecentAlbums() { return g_library->RecentAlbums(); }
inline bool IsLiked(int64_t id) { return g_library->IsLiked(id); }
inline void ToggleLike(const Song& s) { g_library->ToggleLike(s); }
inline void AddRecent(const Song& s) { g_library->AddRecent(s); }
inline bool IsRecent(int64_t id) { return g_library->IsRecent(id); }
inline bool IsRecentAlbum(int64_t id) { return g_library->IsRecentAlbum(id); }
inline void RemoveRecent(int64_t id) { g_library->RemoveRecent(id); }
inline void RemoveRecentAlbum(int64_t id) { g_library->RemoveRecentAlbum(id); }
inline void ClearRecent() { g_library->ClearRecent(); }
} // namespace library

} // namespace som
