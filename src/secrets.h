#pragma once
#include <optional>
#include <string>
#include <string_view>

// The Keychain's stand-in: secrets encrypted with DPAPI for the Windows account that saved them, one
// file each under %LOCALAPPDATA%\som\secrets. They don't roam to another PC and another user of this
// one can't read them. (Credential Manager limits an entry to 2,560 bytes, which a session's tokens
// can pass.)
namespace som::secrets {

inline constexpr std::string_view kLibraryApiKey = "music-server-api-key";
inline constexpr std::string_view kLibraryAccessId = "music-server-access-id";
inline constexpr std::string_view kLibraryAccessSecret = "music-server-access-secret";
inline constexpr std::string_view kAccountSession = "account-session";

std::optional<std::string> Get(std::string_view name);
// Stores `value`, or removes the secret when it is empty.
bool Set(std::string_view name, std::string_view value);

} // namespace som::secrets
