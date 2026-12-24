#pragma once
#include <string>
#include <vector>
#include "model.h"

namespace som::format {

std::string Clock(double seconds); // m:ss
std::string Ago(double seconds); // "5 minutes ago", "yesterday"
std::string Greeting(int hour);
std::string Greeting(); // for now
std::string Year(const std::string& iso);
std::string LongDate(const std::string& iso); // "January 9, 2026"
// iTunes names singles "Title - Single" and EPs "Title - EP".
struct Titled { std::string title, kind; };
Titled AlbumTitle(const std::string& title);
// "Artist — Album" under a song, without the album when it only repeats the song's title.
std::string ArtistAndAlbum(const std::string& artist, const std::string& album, const std::string& title);
std::string Summary(const std::vector<Song>& songs); // "12 songs, 47 minutes"

} // namespace som::format
