#pragma once
#include <string>
#include <string_view>
#include <unordered_map>

// Just enough JSON for the player bridge: the page sends flat objects of strings, numbers and
// booleans. Nested values are skipped rather than parsed.
namespace som::json {

struct Object {
  std::unordered_map<std::string, std::string> fields; // strings unescaped; numbers and booleans as text

  bool Has(const std::string& key) const { return fields.count(key) != 0; }
  std::string Str(const std::string& key, const std::string& fallback = {}) const;
  double Num(const std::string& key, double fallback = 0) const;
  bool Bool(const std::string& key, bool fallback = false) const;
};

bool ParseObject(std::string_view text, Object& out);
std::string Quote(std::string_view s);

} // namespace som::json
