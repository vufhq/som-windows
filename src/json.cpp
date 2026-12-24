#include "json.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <limits>

namespace som::json {
namespace {

const Value kNull;
const std::vector<Value> kNoItems;
const std::vector<Value::Member> kNoMembers;

bool Digit(char c) { return c >= '0' && c <= '9'; }

// A double as a 64-bit integer, toward zero. `fallback` when it doesn't fit.
int64_t Truncate(double d, int64_t fallback) {
  if (!(d >= -9223372036854775808.0 && d < 9223372036854775808.0)) return fallback;
  return (int64_t)d;
}

} // namespace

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
    if (depth > 128 || i_ >= s_.size()) return false;
    const char c = s_[i_];
    if (c == '{') return ParseObject(v, depth);
    if (c == '[') return ParseArray(v, depth);
    if (c == '"') return ParseString(v.data_.emplace<std::string>());
    if (Literal("true")) { v.data_ = true; return true; }
    if (Literal("false")) { v.data_ = false; return true; }
    if (Literal("null")) { v.data_ = std::monostate{}; return true; }
    return ParseNumber(v);
  }

  bool ParseNumber(Value& v) {
    const size_t start = i_;
    if (At('-')) ++i_;
    if (At('0')) ++i_;
    else if (i_ < s_.size() && Digit(s_[i_])) while (i_ < s_.size() && Digit(s_[i_])) ++i_;
    else return false;
    bool whole = true;
    if (At('.')) {
      whole = false;
      ++i_;
      if (i_ >= s_.size() || !Digit(s_[i_])) return false;
      while (i_ < s_.size() && Digit(s_[i_])) ++i_;
    }
    if (At('e') || At('E')) {
      whole = false;
      ++i_;
      if (At('+') || At('-')) ++i_;
      if (i_ >= s_.size() || !Digit(s_[i_])) return false;
      while (i_ < s_.size() && Digit(s_[i_])) ++i_;
    }
    const char *first = s_.data() + start, *last = s_.data() + i_;
    if (whole) {
      int64_t n = 0;
      const auto [end, error] = std::from_chars(first, last, n);
      if (error == std::errc() && end == last) { v.data_ = n; return true; }
    }
    double d = 0;
    const auto [end, error] = std::from_chars(first, last, d);
    if (end != last) return false;
    if (error == std::errc::result_out_of_range) return false;
    v.data_ = d;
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
          if (cp >= 0xD800 && cp <= 0xDBFF) {
            // Half of a surrogate pair means nothing on its own: U+FFFD stands in for it.
            unsigned lo = 0;
            const size_t mark = i_;
            if (i_ + 6 <= s_.size() && s_[i_] == '\\' && s_[i_ + 1] == 'u') {
              i_ += 2;
              if (!Hex4(lo)) return false;
            }
            if (lo >= 0xDC00 && lo <= 0xDFFF) cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            else { cp = 0xFFFD; i_ = mark; }
          } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
            cp = 0xFFFD;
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
    auto& items = v.data_.emplace<std::vector<Value>>();
    Ws();
    if (At(']')) { ++i_; return true; }
    for (;;) {
      Ws();
      if (!ParseValue(items.emplace_back(), depth + 1)) return false;
      Ws();
      if (At(',')) { ++i_; continue; }
      if (At(']')) { ++i_; return true; }
      return false;
    }
  }

  bool ParseObject(Value& v, int depth) {
    ++i_;
    auto& members = v.data_.emplace<std::vector<Value::Member>>();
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
      if (!ParseValue(members.emplace_back(std::move(key), Value{}).second, depth + 1)) return false;
      Ws();
      if (At(',')) { ++i_; continue; }
      if (At('}')) { ++i_; return true; }
      return false;
    }
  }
};

} // namespace detail

Value Value::Parse(std::string_view text, bool* ok) {
  Value v;
  detail::Parser parser(text);
  const bool good = parser.Parse(v);
  if (ok) *ok = good;
  return good ? v : Value();
}

Value::Type Value::type() const {
  switch (data_.index()) {
    case 1: return Type::Bool;
    case 2: case 3: return Type::Number;
    case 4: return Type::String;
    case 5: return Type::Array;
    case 6: return Type::Object;
    default: return Type::Null;
  }
}

const Value& Value::operator[](std::string_view key) const {
  for (const auto& [k, v] : Members())
    if (k == key) return v;
  return kNull;
}

bool Value::Has(std::string_view key) const {
  return std::any_of(Members().begin(), Members().end(), [&](const Member& m) { return m.first == key; });
}

const std::vector<Value>& Value::Items() const {
  const auto* items = std::get_if<std::vector<Value>>(&data_);
  return items ? *items : kNoItems;
}

const std::vector<Value::Member>& Value::Members() const {
  const auto* members = std::get_if<std::vector<Member>>(&data_);
  return members ? *members : kNoMembers;
}

static std::string NumberText(double d) {
  if (!std::isfinite(d)) return "null";
  char buf[40];
  const auto [end, error] = std::to_chars(buf, buf + sizeof buf, d);
  return std::string(buf, end);
}

std::string Value::Str(std::string_view fallback) const {
  if (const auto* s = std::get_if<std::string>(&data_)) return *s;
  if (const auto* n = std::get_if<int64_t>(&data_)) return std::to_string(*n);
  if (const auto* d = std::get_if<double>(&data_)) return NumberText(*d);
  if (const auto* b = std::get_if<bool>(&data_)) return *b ? "true" : "false";
  return std::string(fallback);
}

double Value::Num(double fallback) const {
  if (const auto* n = std::get_if<int64_t>(&data_)) return (double)*n;
  if (const auto* d = std::get_if<double>(&data_)) return *d;
  if (const auto* b = std::get_if<bool>(&data_)) return *b ? 1 : 0;
  if (const auto* s = std::get_if<std::string>(&data_)) {
    double d = 0;
    const auto [end, error] = std::from_chars(s->data(), s->data() + s->size(), d);
    if (error == std::errc() && end != s->data()) return d;
  }
  return fallback;
}

int64_t Value::Int(int64_t fallback) const {
  if (const auto* n = std::get_if<int64_t>(&data_)) return *n;
  if (const auto* d = std::get_if<double>(&data_)) return Truncate(*d, fallback);
  if (const auto* b = std::get_if<bool>(&data_)) return *b ? 1 : 0;
  if (const auto* s = std::get_if<std::string>(&data_)) {
    int64_t n = 0;
    const auto [end, error] = std::from_chars(s->data(), s->data() + s->size(), n);
    if (error == std::errc() && end == s->data() + s->size()) return n;
    const double d = Num(std::numeric_limits<double>::quiet_NaN());
    return std::isfinite(d) ? Truncate(d, fallback) : fallback;
  }
  return fallback;
}

bool Value::Bool(bool fallback) const {
  if (const auto* b = std::get_if<bool>(&data_)) return *b;
  if (const auto* n = std::get_if<int64_t>(&data_)) return *n != 0;
  if (const auto* d = std::get_if<double>(&data_)) return *d != 0;
  if (const auto* s = std::get_if<std::string>(&data_)) return *s == "true";
  return fallback;
}

Value& Value::Set(std::string_view key, Value v) {
  if (!IsObject()) data_ = std::vector<Member>();
  auto& members = std::get<std::vector<Member>>(data_);
  for (auto& [k, existing] : members)
    if (k == key) { existing = std::move(v); return *this; }
  members.emplace_back(std::string(key), std::move(v));
  return *this;
}

Value& Value::Push(Value v) {
  if (!IsArray()) data_ = std::vector<Value>();
  std::get<std::vector<Value>>(data_).push_back(std::move(v));
  return *this;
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

namespace {

void Append(std::string& out, const Value& v, const Style& style, int depth) {
  const auto newline = [&](int d) {
    if (!style.pretty) return;
    out += '\n';
    out.append((size_t)d * 2, ' ');
  };
  switch (v.type()) {
    case Value::Type::Null: out += "null"; break;
    case Value::Type::Bool: out += v.Bool() ? "true" : "false"; break;
    case Value::Type::Number: out += v.Str(); break;
    case Value::Type::String: out += Quote(v.Str()); break;
    case Value::Type::Array: {
      out += '[';
      bool first = true;
      for (const Value& item : v.Items()) {
        if (!first) out += ',';
        first = false;
        newline(depth + 1);
        Append(out, item, style, depth + 1);
      }
      if (!first) newline(depth);
      out += ']';
      break;
    }
    case Value::Type::Object: {
      std::vector<const Value::Member*> members;
      for (const auto& m : v.Members()) members.push_back(&m);
      if (style.sortedKeys)
        std::stable_sort(members.begin(), members.end(), [](const auto* a, const auto* b) { return a->first < b->first; });
      out += '{';
      bool first = true;
      for (const auto* m : members) {
        if (!first) out += ',';
        first = false;
        newline(depth + 1);
        out += Quote(m->first);
        out += style.pretty ? ": " : ":";
        Append(out, m->second, style, depth + 1);
      }
      if (!first) newline(depth);
      out += '}';
      break;
    }
  }
}

} // namespace

std::string Write(const Value& v, Style style) {
  std::string out;
  Append(out, v, style, 0);
  return out;
}

} // namespace som::json
