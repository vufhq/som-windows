#pragma once
#include <optional>
#include <string>
#include <string_view>

// Where som keeps its files, and writing them safely.
namespace som::files {

// %APPDATA%\som: what belongs to the listener (library, playlists, settings). Created if missing.
std::wstring Roaming();
// %LOCALAPPDATA%\som: what belongs to this PC (secrets, the server's song list, caches).
std::wstring Local();
// Keeps everything under one folder instead, for tests and trying som out beside a real library.
// SOM_PROFILE_DIR does the same for the app.
void SetProfile(const std::wstring& folder);

bool MakeFolder(const std::wstring& path); // and any missing above it
std::optional<std::string> Read(const std::wstring& path);
// Writes beside the file and swaps it in, so a crash never leaves half of one.
bool Write(const std::wstring& path, std::string_view data);
bool Remove(const std::wstring& path); // true when it is gone, including when it never was there

} // namespace som::files
