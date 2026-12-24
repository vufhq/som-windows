#pragma once
#include <cfloat>
#include <string>
#include <string_view>
#include <vector>
#include "imgui.h"

// Words and symbols. DirectWrite lays text out, so every script is shaped and finds a font, and Direct2D
// draws each piece once into a shared texture; after that it is a tinted picture. The Mac app uses San
// Francisco, which can't be shipped: Inter stands in, at the same size and weight and with San Francisco's
// line height, so text sits where it does on the Mac.
namespace som::type {

enum class Weight { Regular = 400, Medium = 500, Semibold = 600, Bold = 700, Heavy = 800 };
enum class Align { Left, Center, Right };

struct Style {
  float size = 13; // in pixels, as are the rest
  Weight weight = Weight::Regular;
  int lines = 1; // at most this many, the last ending in "…"; 0 for as many as it takes
  Align align = Align::Left;
  bool digits = false; // figures all one width, for times and counts
  float tracking = 0;    // added after each character
  float lineSpacing = 0; // added between lines
  bool mono = false;
};

// `fonts` is the folder with Inter in it.
void Init(const std::wstring& fonts);
void Shutdown();
void BeginFrame();

float LineHeight(const Style& style);
// The space the text takes when it may be `width` wide.
ImVec2 Measure(std::string_view text, const Style& style, float width = FLT_MAX);
// Draws it with its top left at `at`, or within `width` for the other alignments, and says what it measured.
// `blur` softens it by that many pixels.
ImVec2 Draw(ImDrawList* dl, ImVec2 at, ImU32 color, std::string_view text, const Style& style, float width = FLT_MAX, float blur = 0);

// The symbols, after the SF Symbols the Mac uses (named beside each path in icons.cpp) and drawn to their
// proportions.
enum class Icon {
  Play, PlayOutline, Pause, Backward, Forward, Shuffle, Repeat, RepeatOne, Heart, HeartFill, HeartSlash, SpeakerWave,
  SpeakerSlash, HouseFill, GridFill, Magnifier, NoteList, Note, Mic, Stack, StackFill, Person, ClockFill, History, Books,
  ListBullet, QuoteBubble, QuoteText, Ellipsis, EllipsisCircle, Plus, Pencil, Trash, MinusCircle, Checkmark, CheckCircleFill,
  Xmark, ChevronLeft, ChevronRight, ChevronDown, ChevronUpDown, ArrowUpRight, ArrowToTop, ArrowClockwise, Sync, PlayNext,
  AddToQueue, ThumbsDown, Infinity, CloudSlash, CloudWarning, WarningCircle, WarningFill, WifiWarning, LockWarning, Server,
  Asterisk, Menu, Sidebar, House, Globe, Clock, Mark, Minimize, Maximize, Restore, Close,
  Count,
};
// Centred on `center`, at the size it would have beside text of `size`.
void Symbol(ImDrawList* dl, Icon icon, ImVec2 center, float size, ImU32 color, Weight weight = Weight::Regular);

// "som" as the Mac's logotype sets it, in heavy rounded letters: Inter's own, with their corners turned.
// Draws it with its top left at `at` and says what it measured.
ImVec2 Logotype(ImDrawList* dl, ImVec2 at, float size, ImU32 color);

// A soft shadow under a rounded box, as SwiftUI's shadow(radius:y:) casts it.
void Shadow(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding, float radius, float offsetY, ImU32 color);

// How many textures hold it all, for the tests.
int Pages();
// Everything Draw is asked for goes into the list too, while there is one: what the screen says, for the tests.
struct Said { std::string text; ImVec2 at, size; ImU32 color; bool cut = false; }; // `cut`: it ends in "…"
void Listen(std::vector<Said>* into);

} // namespace som::type
