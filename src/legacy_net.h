#pragma once
#include <cstdlib>
#include "net.h"

// What the old sign-in still uses. Goes away with it.
namespace som::net {

inline std::string EnvOr(const char* name, const char* fallback) {
  char buf[2048];
  size_t n = 0;
  return getenv_s(&n, buf, sizeof buf, name) == 0 && n > 1 ? buf : fallback;
}
inline std::string SupabaseUrl() { return EnvOr("SOM_SUPABASE_URL", "https://zbacqoaewxrhkrbifqyb.supabase.co"); }
inline std::string SupabaseAnonKey() { return EnvOr("SOM_SUPABASE_ANON_KEY", "sb_publishable_DlhlSynpGOxaXcgv4D7tPw_pv5PR02D"); }

inline void Post(std::string url, std::string body, Callback done, const std::string& apiKey) {
  Request r{std::move(url), "POST", {{"Content-Type", "application/json"}, {"apikey", apiKey}}, std::move(body)};
  Send(Client::Account, std::move(r), std::move(done));
}

} // namespace som::net
