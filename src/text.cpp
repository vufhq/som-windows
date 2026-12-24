#include "text.h"
#include <windows.h>
#include <icu.h>
#include <algorithm>
#include <memory>

namespace som::text {
namespace {

const UNormalizer2* Nfd() {
  static const UNormalizer2* n = [] { UErrorCode e = U_ZERO_ERROR; return unorm2_getNFDInstance(&e); }();
  return n;
}

const UNormalizer2* Nfkd() {
  static const UNormalizer2* n = [] { UErrorCode e = U_ZERO_ERROR; return unorm2_getNFKDInstance(&e); }();
  return n;
}

bool IsMark(char32_t c) { return c >= 0x300 && (U_GET_GC_MASK((UChar32)c) & U_GC_M_MASK) != 0; }

// Continues the character before it rather than starting one.
bool Extends(char32_t c) {
  return c >= 0x300 && (IsMark(c) || c == 0x200D || u_hasBinaryProperty((UChar32)c, UCHAR_GRAPHEME_EXTEND) ||
                        u_hasBinaryProperty((UChar32)c, UCHAR_EMOJI_MODIFIER));
}

std::u16string Utf16(std::string_view s) {
  std::u16string out;
  out.reserve(s.size());
  for (size_t at = 0; at < s.size();) {
    const char32_t c = Next(s, at);
    if (c < 0x10000) out += (char16_t)c;
    else { out += (char16_t)(0xD800 + ((c - 0x10000) >> 10)); out += (char16_t)(0xDC00 + ((c - 0x10000) & 0x3FF)); }
  }
  return out;
}

std::string Utf8(const char16_t* s, int length) {
  std::string out;
  out.reserve(length);
  for (int i = 0; i < length;) {
    UChar32 c;
    U16_NEXT(s, i, length, c);
    Append(out, U_IS_SURROGATE(c) ? 0xFFFD : (char32_t)c);
  }
  return out;
}

const UChar* U(const std::u16string& s) { return reinterpret_cast<const UChar*>(s.data()); }
const UChar* U(const char16_t* s) { return reinterpret_cast<const UChar*>(s); }
UChar* U(char16_t* s) { return reinterpret_cast<UChar*>(s); }

bool Ascii(std::string_view s) { return std::all_of(s.begin(), s.end(), [](char c) { return (unsigned char)c < 0x80; }); }

// CFStringFold's limit: accents come off scripts below this, and stay on those above.
constexpr char32_t kAccentsEnd = 0x0510;

void FoldInto(std::string& out, std::string_view s, bool width) {
  for (size_t at = 0; at < s.size();) {
    char32_t c = Next(s, at);
    if (c < 0x80) {
      Append(out, c >= 'A' && c <= 'Z' ? c + 32 : c);
    } else {
      char16_t buffer[32];
      if (width && c >= 0xFF00 && c <= 0xFFEF) {
        UErrorCode e = U_ZERO_ERROR;
        const int n = unorm2_getDecomposition(Nfkd(), (UChar32)c, U(buffer), 32, &e);
        if (n > 0 && U_SUCCESS(e)) { UChar32 first; U16_GET(buffer, 0, 0, n, first); c = (char32_t)first; }
      }
      UErrorCode e = U_ZERO_ERROR;
      const int n = unorm2_getDecomposition(Nfd(), (UChar32)c, U(buffer), 32, &e);
      if (n > 0 && U_SUCCESS(e)) {
        UChar32 first;
        U16_GET(buffer, 0, 0, n, first);
        if ((char32_t)first < kAccentsEnd) c = (char32_t)first;
      }
      char16_t source[2], folded[8];
      int length = 0;
      U16_APPEND_UNSAFE(source, length, (UChar32)c);
      e = U_ZERO_ERROR;
      const int m = u_strFoldCase(U(folded), 8, U(source), length, U_FOLD_CASE_DEFAULT, &e);
      if (U_SUCCESS(e) && m > 0) out += Utf8(folded, m);
      else Append(out, c);
    }
    const bool strip = c < kAccentsEnd;
    while (at < s.size()) {
      size_t next = at;
      const char32_t mark = Next(s, next);
      if (!IsMark(mark)) break;
      if (!strip) Append(out, mark);
      at = next;
    }
  }
}

UCollator* NaturalOrder() {
  static UCollator* collator = [] {
    UErrorCode e = U_ZERO_ERROR;
    wchar_t locale[LOCALE_NAME_MAX_LENGTH] = {};
    GetUserDefaultLocaleName(locale, LOCALE_NAME_MAX_LENGTH);
    char name[LOCALE_NAME_MAX_LENGTH] = {};
    WideCharToMultiByte(CP_UTF8, 0, locale, -1, name, sizeof name, nullptr, nullptr);
    char icu[ULOC_FULLNAME_CAPACITY] = {};
    int parsed = 0;
    uloc_forLanguageTag(name, icu, sizeof icu, &parsed, &e);
    if (U_FAILURE(e)) { e = U_ZERO_ERROR; icu[0] = 0; }
    UCollator* c = ucol_open(icu, &e);
    if (U_FAILURE(e)) { e = U_ZERO_ERROR; c = ucol_open("", &e); }
    if (U_FAILURE(e)) return (UCollator*)nullptr;
    ucol_setAttribute(c, UCOL_NUMERIC_COLLATION, UCOL_ON, &e);
    return c;
  }();
  return collator;
}

template <class Map> std::string Mapped(std::string_view s, Map map) {
  const std::u16string source = Utf16(s);
  std::u16string out(source.size() * 2 + 8, u'\0');
  UErrorCode e = U_ZERO_ERROR;
  int n = map(U(out.data()), (int)out.size(), U(source), (int)source.size(), &e);
  if (e == U_BUFFER_OVERFLOW_ERROR) {
    out.resize(n + 1);
    e = U_ZERO_ERROR;
    n = map(U(out.data()), (int)out.size(), U(source), (int)source.size(), &e);
  }
  return U_SUCCESS(e) ? Utf8(out.data(), n) : std::string(s);
}

template <class Drop> std::string TrimIf(std::string_view s, Drop drop) {
  size_t first = 0;
  while (first < s.size()) {
    size_t next = first;
    if (!drop(Next(s, next))) break;
    first = next;
  }
  size_t last = first;
  for (size_t at = first; at < s.size();)
    if (!drop(Next(s, at))) last = at;
  return std::string(s.substr(first, last - first));
}

bool Blank(char32_t c) { return c == ' ' || c == '\t' || (c >= 0x80 && u_charType((UChar32)c) == U_SPACE_SEPARATOR); }
bool Break(char32_t c) { return (c >= 0x0A && c <= 0x0D) || c == 0x85 || c == 0x2028 || c == 0x2029; }

// Calls `each` with the byte position after every character; stops when it returns false.
template <class Each> void Characters(std::string_view s, Each each) {
  if (Ascii(s)) {
    for (size_t at = 0; at < s.size();) {
      at += s[at] == '\r' && at + 1 < s.size() && s[at + 1] == '\n' ? 2 : 1;
      if (!each(at)) return;
    }
    return;
  }
  const std::u16string wide = Utf16(s);
  UErrorCode e = U_ZERO_ERROR;
  UBreakIterator* breaks = ubrk_open(UBRK_CHARACTER, "", U(wide), (int)wide.size(), &e);
  if (U_FAILURE(e)) return;
  size_t bytes = 0, units = 0;
  for (int end = ubrk_next(breaks); end != UBRK_DONE; end = ubrk_next(breaks)) {
    while (units < (size_t)end && bytes < s.size()) units += Next(s, bytes) >= 0x10000 ? 2 : 1;
    if (!each(bytes)) break;
  }
  ubrk_close(breaks);
}

} // namespace

char32_t Next(std::string_view s, size_t& at) {
  const auto byte = [&](size_t i) { return (unsigned char)s[i]; };
  const unsigned char b = byte(at++);
  if (b < 0x80) return b;
  const int more = b >= 0xF0 && b < 0xF5 ? 3 : b >= 0xE0 ? 2 : b >= 0xC2 && b < 0xE0 ? 1 : 0;
  if (!more || b >= 0xF5 || at + more > s.size()) return 0xFFFD;
  char32_t c = b & (0x3F >> more);
  for (int i = 0; i < more; ++i) {
    if ((byte(at + i) & 0xC0) != 0x80) return 0xFFFD;
    c = (c << 6) | (byte(at + i) & 0x3F);
  }
  static const char32_t smallest[] = {0, 0x80, 0x800, 0x10000};
  if (c < smallest[more] || c > 0x10FFFF || (c >= 0xD800 && c < 0xE000)) return 0xFFFD;
  at += more;
  return c;
}

void Append(std::string& out, char32_t c) {
  if (c < 0x80) out += (char)c;
  else if (c < 0x800) { out += (char)(0xC0 | (c >> 6)); out += (char)(0x80 | (c & 0x3F)); }
  else if (c < 0x10000) { out += (char)(0xE0 | (c >> 12)); out += (char)(0x80 | ((c >> 6) & 0x3F)); out += (char)(0x80 | (c & 0x3F)); }
  else { out += (char)(0xF0 | (c >> 18)); out += (char)(0x80 | ((c >> 12) & 0x3F)); out += (char)(0x80 | ((c >> 6) & 0x3F)); out += (char)(0x80 | (c & 0x3F)); }
}

std::string Fold(std::string_view s, bool width) {
  std::string out;
  out.reserve(s.size());
  FoldInto(out, s, width);
  return out;
}

std::string Normalize(std::string_view s) {
  std::string spelled;
  spelled.reserve(s.size() + 8);
  for (char c : s) {
    if (c == '&') spelled += " and ";
    else spelled += c;
  }
  const std::string folded = Fold(spelled);
  std::string result;
  result.reserve(folded.size());
  bool gap = false;
  for (size_t at = 0; at < folded.size();) {
    const size_t start = at;
    const char32_t c = Next(folded, at);
    // A character is judged by what it starts with, and keeps whatever continues it.
    const size_t head = at;
    while (at < folded.size()) {
      size_t next = at;
      if (!Extends(Next(folded, next))) break;
      at = next;
    }
    if (at == head && (c == '\'' || c == '`' || c == 0x2019 || c == 0x2018 || c == 0xB4)) continue;
    const bool kept = c < 0x80 ? (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')
                               : u_hasBinaryProperty((UChar32)c, UCHAR_ALPHABETIC) || u_getIntPropertyValue((UChar32)c, UCHAR_NUMERIC_TYPE) != U_NT_NONE;
    if (!kept) { gap = true; continue; }
    if (gap && !result.empty()) result += ' ';
    gap = false;
    result.append(folded, start, at - start);
  }
  return result;
}

bool ContainsWords(std::string_view text, std::string_view words) {
  for (size_t at = text.find(words); at != std::string_view::npos; at = text.find(words, at + 1)) {
    const size_t end = at + words.size();
    if ((at == 0 || text[at - 1] == ' ') && (end == text.size() || text[end] == ' ')) return true;
    if (at + 1 > text.size()) break;
  }
  return false;
}

bool SameIgnoringAccents(std::string_view a, std::string_view b) { return a == b || Fold(a, false) == Fold(b, false); }

int CompareNaturally(std::string_view a, std::string_view b) {
  UCollator* order = NaturalOrder();
  if (!order) return a.compare(b);
  UErrorCode e = U_ZERO_ERROR;
  // Windows 10's oldest ICU takes UTF-8 here too.
  const UCollationResult r = ucol_strcollUTF8(order, a.data(), (int)a.size(), b.data(), (int)b.size(), &e);
  if (U_FAILURE(e)) return a.compare(b);
  return r == UCOL_LESS ? -1 : r == UCOL_GREATER ? 1 : 0;
}

std::string Lower(std::string_view s) {
  if (Ascii(s)) {
    std::string out(s);
    for (char& c : out) if (c >= 'A' && c <= 'Z') c += 32;
    return out;
  }
  return Mapped(s, [](UChar* out, int n, const UChar* in, int m, UErrorCode* e) { return u_strToLower(out, n, in, m, "", e); });
}

std::string Upper(std::string_view s) {
  if (Ascii(s)) {
    std::string out(s);
    for (char& c : out) if (c >= 'a' && c <= 'z') c -= 32;
    return out;
  }
  return Mapped(s, [](UChar* out, int n, const UChar* in, int m, UErrorCode* e) { return u_strToUpper(out, n, in, m, "", e); });
}

std::string Trim(std::string_view s) { return TrimIf(s, Blank); }
std::string TrimLines(std::string_view s) { return TrimIf(s, [](char32_t c) { return Blank(c) || Break(c); }); }

bool HasSpace(std::string_view s) {
  for (size_t at = 0; at < s.size();)
    if (const char32_t c = Next(s, at); Blank(c) || Break(c)) return true;
  return false;
}

size_t Length(std::string_view s) {
  size_t n = 0;
  Characters(s, [&](size_t) { ++n; return true; });
  return n;
}

std::string Prefix(std::string_view s, size_t characters) {
  if (s.size() <= characters) return std::string(s);
  size_t n = 0, end = 0;
  if (characters > 0) Characters(s, [&](size_t at) { end = at; return ++n < characters; });
  return std::string(s.substr(0, end));
}

size_t FindIgnoringCase(std::string_view s, std::string_view needle) {
  const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; };
  const auto it = std::search(s.begin(), s.end(), needle.begin(), needle.end(), [&](char a, char b) { return lower(a) == lower(b); });
  return it == s.end() ? (needle.empty() ? 0 : std::string_view::npos) : it - s.begin();
}

std::string RegionName(const std::string& region) {
  char16_t name[128];
  UErrorCode e = U_ZERO_ERROR;
  const int n = uloc_getDisplayCountry(("und_" + region).c_str(), "en_US", U(name), 128, &e);
  return U_SUCCESS(e) && n > 0 && n < 128 ? Utf8(name, n) : region;
}

} // namespace som::text
