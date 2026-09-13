#include "json.h"
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace som::json {

namespace detail {

class Parser {
public:
  explicit Parser(std::string_view s) : s_(s) {}

  bool Parse(Value& out) {
    Ws();
    if (!ParseValue(out, 0)) return false;
    Ws();
    return i_ == s_.size();
  }

private:
  std::string_view s_;
  size_t i_ = 0;

  void Ws() { while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r')) ++i_; }
  bool At(char c) const { return i_ < s_.size() && s_[i_] == c; }
  bool Literal(std::string_view word) {
    if (s_.substr(i_, word.size()) != word) return false;
    i_ += word.size();
    return true;
  }

  bool ParseValue(Value& v, int depth) {
    if (depth > 64 || i_ >= s_.size()) return false;
    const char c = s_[i_];
    if (c == '{') return ParseObject(v, depth);
    if (c == '[') return ParseArray(v, depth);
    if (c == '"') { v.type_ = Value::Type::String; return ParseString(v.string_); }
    if (Literal("true")) { v.type_ = Value::Type::Bool; v.bool_ = true; return true; }
    if (Literal("false")) { v.type_ = Value::Type::Bool; v.bool_ = false; return true; }
    if (Literal("null")) { v.type_ = Value::Type::Null; return true; }
    return ParseNumber(v);
  }

  bool ParseNumber(Value& v) {
    const size_t start = i_;
    while (i_ < s_.size() && (std::isdigit((unsigned char)s_[i_]) || std::strchr("+-.eE", s_[i_]))) ++i_;
    if (i_ == start) return false;
    const std::string text(s_.substr(start, i_ - start));
    char* end = nullptr;
    v.number_ = std::strtod(text.c_str(), &end);
    if (end != text.c_str() + text.size()) return false;
    v.type_ = Value::Type::Number;
    return true;
  }

  static void AppendUtf8(std::string& out, unsigned cp) {
    if (cp < 0x80) out += (char)cp;
    else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
    else { out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 0x3F)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
  }

  bool Hex4(unsigned& v) {
    if (i_ + 4 > s_.size()) return false;
    v = 0;
    for (int k = 0; k < 4; ++k) {
      const char c = s_[i_++];
      v <<= 4;
      if (c >= '0' && c <= '9') v |= c - '0';
      else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
      else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
      else return false;
    }
    return true;
  }

  bool ParseString(std::string& out) {
    if (!At('"')) return false;
    ++i_;
    while (i_ < s_.size()) {
      const char c = s_[i_++];
      if (c == '"') return true;
      if (c != '\\') { out += c; continue; }
      if (i_ >= s_.size()) return false;
      switch (s_[i_++]) {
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
          if (cp >= 0xD800 && cp <= 0xDBFF && i_ + 6 <= s_.size() && s_[i_] == '\\' && s_[i_ + 1] == 'u') {
            i_ += 2;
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

  bool ParseArray(Value& v, int depth) {
    ++i_;
    v.type_ = Value::Type::Array;
    Ws();
    if (At(']')) { ++i_; return true; }
    for (;;) {
      Ws();
      v.array_.emplace_back();
      if (!ParseValue(v.array_.back(), depth + 1)) return false;
      Ws();
      if (At(',')) { ++i_; continue; }
      if (At(']')) { ++i_; return true; }
      return false;
    }
  }

  bool ParseObject(Value& v, int depth) {
    ++i_;
    v.type_ = Value::Type::Object;
    Ws();
    if (At('}')) { ++i_; return true; }
    for (;;) {
      Ws();
      std::string key;
      if (!ParseString(key)) return false;
      Ws();
      if (!At(':')) return false;
      ++i_;
      Ws();
      v.object_.emplace_back(std::move(key), Value{});
      if (!ParseValue(v.object_.back().second, depth + 1)) return false;
      Ws();
      if (At(',')) { ++i_; continue; }
      if (At('}')) { ++i_; return true; }
      return false;
    }
  }
};

} // namespace detail

namespace {
const Value kNull;
}

Value Value::Parse(std::string_view text, bool* ok) {
  Value v;
  detail::Parser parser(text);
  const bool good = parser.Parse(v);
  if (ok) *ok = good;
  return good ? v : Value();
}

const Value& Value::operator[](std::string_view key) const {
  if (type_ != Type::Object) return kNull;
  for (const auto& [k, v] : object_)
    if (k == key) return v;
  return kNull;
}

std::string Value::Str(std::string_view fallback) const {
  switch (type_) {
    case Type::String: return string_;
    case Type::Number: {
      char buf[32];
      if (std::fabs(number_) < 1e15 && number_ == std::floor(number_)) snprintf(buf, sizeof buf, "%lld", (long long)number_);
      else snprintf(buf, sizeof buf, "%g", number_);
      return buf;
    }
    case Type::Bool: return bool_ ? "true" : "false";
    default: return std::string(fallback);
  }
}

double Value::Num(double fallback) const {
  switch (type_) {
    case Type::Number: return number_;
    case Type::Bool: return bool_ ? 1 : 0;
    case Type::String: {
      char* end = nullptr;
      const double v = std::strtod(string_.c_str(), &end);
      return end && end != string_.c_str() ? v : fallback;
    }
    default: return fallback;
  }
}

int64_t Value::Int(int64_t fallback) const {
  if (type_ == Type::Null || type_ == Type::Array || type_ == Type::Object) return fallback;
  return (int64_t)Num((double)fallback);
}

bool Value::Bool(bool fallback) const {
  switch (type_) {
    case Type::Bool: return bool_;
    case Type::Number: return number_ != 0;
    case Type::String: return string_ == "true";
    default: return fallback;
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

} // namespace som::json
