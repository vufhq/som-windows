#pragma once
#include <optional>
#include <string>
#include <utility>
#include <vector>

// What the Mac's shared URLCache does for catalog answers and covers: keeps them on disk for as long
// as the server's own headers allow, up to 128 MB, so covers show at once next time. Only the general
// client uses it. Requests to the music server and the account service never come near it.
namespace som::net::cache {

using Headers = std::vector<std::pair<std::string, std::string>>;

struct Entry {
  std::string body, etag, modified;
  bool fresh = false; // may be used without asking the server
};

std::string Key(const std::string& url); // a file name; the URL itself is not kept
std::optional<Entry> Load(const std::string& key);
void Store(const std::string& key, const Headers& headers, const std::string& body);
// The server said the copy is still good.
void Refresh(const std::string& key, const Entry& entry, const Headers& headers);
// Seconds a response may be used for; negative when it mustn't be kept.
double Lifetime(const Headers& headers);
void Trim(unsigned long long maxBytes);

} // namespace som::net::cache
