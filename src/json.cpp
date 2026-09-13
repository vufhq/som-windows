#include "json.h"
#include <cstdlib>

namespace som::json {
namespace {

struct Reader {
  std::string_view s;
  size_t i = 0;

  void Ws() { while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i; }
  bool Eat(char c) { Ws(); if (i < s.size() && s[i] == c) { ++i; return true; } return false; }

  static void AppendUtf8(std::string& out, unsigned cp) {
    if (cp < 0x80) out += (char)cp;
    else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
    else { out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 0x3F)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
  }

  bool Hex4(unsigned& v) {
    if (i + 4 > s.size()) return false;
    v = 0;
    for (int k = 0; k < 4; ++k) {
      char c = s[i++];
      v <<= 4;
      if (c >= '0' && c <= '9') v |= c - '0';
      else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
      else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
      else return false;
    }
    return true;
  }

  bool String(std::string& out) {
    Ws();
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    while (i < s.size()) {
      char c = s[i++];
      if (c == '"') return true;
      if (c != '\\') { out += c; continue; }
      if (i >= s.size()) return false;
      char e = s[i++];
      switch (e) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case '/': out += '/'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u': {
          unsigned cp;
          if (!Hex4(cp)) return false;
          if (cp >= 0xD800 && cp <= 0xDBFF && i + 6 <= s.size() && s[i] == '\\' && s[i + 1] == 'u') {
            i += 2;
            unsigned lo;
            if (!Hex4(lo)) return false;
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
          }
          AppendUtf8(out, cp);
          break;
        }
        default: return false;
      }
    }
    return false;
  }

  // Skip a nested object or array, including any strings inside it.
  bool SkipNested() {
    int depth = 0;
    while (i < s.size()) {
      char c = s[i];
      if (c == '"') { std::string ignored; if (!String(ignored)) return false; continue; }
      ++i;
      if (c == '{' || c == '[') ++depth;
      else if (c == '}' || c == ']') { if (--depth == 0) return true; }
    }
    return false;
  }
};

} // namespace

bool ParseObject(std::string_view text, Object& out) {
  Reader r{text};
  if (!r.Eat('{')) return false;
  if (r.Eat('}')) return true;
  for (;;) {
    std::string key;
    if (!r.String(key) || !r.Eat(':')) return false;
    r.Ws();
    if (r.i >= r.s.size()) return false;
    char c = r.s[r.i];
    if (c == '"') {
      std::string v;
      if (!r.String(v)) return false;
      out.fields[key] = std::move(v);
    } else if (c == '{' || c == '[') {
      if (!r.SkipNested()) return false;
    } else {
      size_t start = r.i;
      while (r.i < r.s.size() && r.s[r.i] != ',' && r.s[r.i] != '}' && r.s[r.i] != ' ') ++r.i;
      out.fields[key] = std::string(r.s.substr(start, r.i - start));
    }
    if (r.Eat(',')) continue;
    return r.Eat('}');
  }
}

std::string Quote(std::string_view s) {
  std::string out = "\"";
  for (unsigned char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) { char buf[8]; snprintf(buf, sizeof buf, "\\u%04x", c); out += buf; }
        else out += (char)c;
    }
  }
  return out + "\"";
}

std::string Object::Str(const std::string& key, const std::string& fallback) const {
  auto it = fields.find(key);
  return it == fields.end() ? fallback : it->second;
}

double Object::Num(const std::string& key, double fallback) const {
  auto it = fields.find(key);
  if (it == fields.end() || it->second.empty() || it->second == "null") return fallback;
  return std::strtod(it->second.c_str(), nullptr);
}

bool Object::Bool(const std::string& key, bool fallback) const {
  auto it = fields.find(key);
  if (it == fields.end()) return fallback;
  return it->second == "true";
}

} // namespace som::json
