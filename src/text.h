#pragma once
#include <string>
#include <string_view>
#include <vector>

// Text the way the Mac app compares, sorts and trims it, so a song matches the same entry and a list
// has the same order on both. Everything is UTF-8. Built on the ICU that comes with Windows, whose
// data Foundation's own rules are drawn from.
namespace som::text {

// Swift's folding(options: [.caseInsensitive, .diacriticInsensitive, .widthInsensitive]): lower case,
// ordinary width, and no accents on Latin, Greek and Cyrillic letters. Marks in other scripts stay,
// since there they make a different letter (か and が, say).
std::string Fold(std::string_view s, bool width = true);
// For matching titles and names: folded, without punctuation, single-spaced, "&" read as "and".
// "Don’t Stop (Live!)" -> "dont stop live".
std::string Normalize(std::string_view s);
// Whole words only, so "drake" is not found in "drakeo the ruler". Both sides already normalized.
bool ContainsWords(std::string_view text, std::string_view words);
// Equal but for capitals and accents.
bool SameIgnoringAccents(std::string_view a, std::string_view b);

// The order Finder uses, in the listener's language: "Track 2" before "Track 10". <0, 0 or >0.
int CompareNaturally(std::string_view a, std::string_view b);

std::string Lower(std::string_view s);
std::string Upper(std::string_view s);

std::string Trim(std::string_view s);       // spaces and tabs of any script
std::string TrimLines(std::string_view s);  // and line breaks
bool HasSpace(std::string_view s);          // any whitespace at all

// Characters as a reader counts them: "é" is one however it is written, and so is a family emoji.
size_t Length(std::string_view s);
std::string Prefix(std::string_view s, size_t characters);

// The byte position of `needle`, whatever the capitals of A to Z; npos when absent.
size_t FindIgnoringCase(std::string_view s, std::string_view needle);

// The next character, moving `at` past it. U+FFFD for bytes that aren't UTF-8.
char32_t Next(std::string_view s, size_t& at);
void Append(std::string& out, char32_t c);

// "Germany" for "DE", in English.
std::string RegionName(const std::string& region);

} // namespace som::text
