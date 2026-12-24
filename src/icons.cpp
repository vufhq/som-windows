#include "icons.h"
#include <array>
#include <format>

namespace som::icons {
namespace {

std::string Box(float x, float y, float w, float h, float r) {
  return std::format("M{} {} h{} a{} {} 0 0 1 {} {} v{} a{} {} 0 0 1 {} {} h{} a{} {} 0 0 1 {} {} v{} a{} {} 0 0 1 {} {} z ", x + r, y, w - 2 * r, r, r, r, r,
                     h - 2 * r, r, r, -r, r, -(w - 2 * r), r, r, -r, -r, -(h - 2 * r), r, r, r, -r);
}
std::string Disc(float x, float y, float r) { return std::format("M{} {} a{} {} 0 1 1 {} 0 a{} {} 0 1 1 {} 0 z ", x - r, y, r, r, 2 * r, r, r, -2 * r); }
// One closing quote mark, its dot centred on x,y.
std::string Quote(float x, float y, float r) {
  return std::format("M{} {} a{} {} 0 1 0 {} {} c{} {} {} {} {} {} c{} {} {} {} {} {} z ", x + r, y, r, r, -r * 1.1f, r * 0.98f, -r * 0.1f, r * 0.6f, -r * 0.4f,
                     r * 0.9f, -r * 0.9f, r * 1.3f, r * 1.2f, -r * 0.3f, r * 2, -r * 1.2f, r * 2, -r * 2.28f);
}

Op Fill(std::string path, float round = 0) { return {Op::Fill, std::move(path), 1, round}; }
Op Line(std::string path, float width = 1) { return {Op::Stroke, std::move(path), width}; }
Op Cut(std::string path, float width) { return {Op::Erase, std::move(path), width}; }
Op Hole(std::string path) { return {Op::EraseFill, std::move(path)}; }

const std::string kHeart = "M0 41 C-4 41 -46 14 -46 -14 C-46 -30 -35 -41 -21 -41 C-12 -41 -4 -36 0 -28 C4 -36 12 -41 21 -41 C35 -41 46 -30 46 -14 C46 14 4 41 0 41 Z";
const std::string kCloud =
    "M-31 28 C-46 28 -57 19 -57 6 C-57 -5 -50 -13 -40 -15 C-37 -29 -26 -38 -10 -38 C5 -38 16 -31 21 -19 C23 -20 25 -20 28 -20 C43 -20 55 -10 55 4 C55 18 44 28 30 28 Z";
const std::string kSpeaker = "M-54 -13 H-41 L-20 -31 V31 L-41 13 H-54 Z";

std::vector<Op> Make(type::Icon icon) {
  using enum type::Icon;
  switch (icon) {
  case Play: return {Fill("M-26 -34 L33 0 L-26 34 Z", 5)};                                       // play.fill
  case PlayOutline: return {Line("M-27 -36 L36 0 L-27 36 Z")};                                    // play
  case Pause: return {Fill(Box(-30, -38, 21, 76, 5) + Box(9, -38, 21, 76, 5))};                  // pause.fill
  case Backward: return {Fill("M-9 -27 L-53 0 L-9 27 Z M50 -27 L6 0 L50 27 Z", 4.5f)};           // backward.fill
  case Forward: return {Fill("M9 -27 L53 0 L9 27 Z M-50 -27 L-6 0 L-50 27 Z", 4.5f)};            // forward.fill
  case Shuffle:                                                                                   // shuffle
    return {Line("M-50 24 H-39 C-28 24 -22 20 -16 12 L15 -12 C21 -20 27 -24 38 -24"), Line("M-50 -24 H-39 C-28 -24 -22 -20 -16 -12 L-10 -6.5 M9 6.5 L15 12 C21 20 27 24 38 24"),
            Fill("M37 -36 L52 -24 L37 -12 Z M37 12 L52 24 L37 36 Z", 2.5f)};
  case Repeat:                                                                                    // repeat
    return {Line("M-47 0 V-6 C-47 -19 -39 -27 -26 -27 H28 M47 0 V6 C47 19 39 27 26 27 H-28"), Fill("M27 -40 L43 -27 L27 -14 Z M-27 14 L-43 27 L-27 40 Z", 2.5f)};
  case RepeatOne:                                                                                 // repeat.1
    return {Line("M-47 0 V-6 C-47 -19 -39 -27 -26 -27 H4 M47 4 V6 C47 19 39 27 26 27 H-28"), Fill("M3 -40 L19 -27 L3 -14 Z M-27 14 L-43 27 L-27 40 Z", 2.5f),
            Line("M36 -34 L46 -41 V-14")};
  case Heart: return {Line(kHeart)};                                                              // heart
  case HeartFill: return {Fill(kHeart, 4.4f)};                                                    // heart.fill
  case HeartSlash: return {Line(kHeart), Cut("M-44 -46 L44 46", 3), Line("M-44 -46 L44 46")};     // heart.slash
  case SpeakerWave:                                                                               // speaker.wave.2.fill
    return {Fill(kSpeaker, 4.5f), Line("M-2 -17 C6 -7 6 7 -2 17 M14 -30 C29 -12 29 12 14 30 M31 -42 C52 -17 52 17 31 42", 0.95f)};
  case SpeakerSlash: return {Fill("M-32 -13 H-19 L10 -38 V38 L-19 13 H-32 Z", 4.5f), Cut("M-43 -43 L40 40", 3), Line("M-43 -43 L40 40")}; // speaker.slash.fill
  case HouseFill:                                                                                 // house.fill
    return {Line("M-50 2 L-4 -38 Q0 -41 4 -38 L50 2", 1.1f), Fill("M-32 10 L0 -18 L32 10 V37 H-32 Z", 4.5f), Hole(Box(-11, 14, 22, 40, 2)), Fill("M27 -36 H37 V-14 L27 -23 Z", 1.5f)};
  case GridFill: return {Fill(Box(-45, -45, 40, 40, 9) + Box(5, -45, 40, 40, 9) + Box(-45, 5, 40, 40, 9) + Box(5, 5, 40, 40, 9))}; // square.grid.2x2.fill
  case Magnifier: return {Line(Disc(-7, -7, 34)), Line("M18 18 L42 42", 1.15f)};                  // magnifyingglass
  case NoteList:                                                                                  // music.note.list
    return {Line("M-50 -33 H4 M-50 -9 H4 M-50 15 H-12"), Fill("M35 28 C35 36 27 42 18 42 C10 42 4 38 4 31 C4 23 12 17 21 17 C27 17 35 20 35 28 Z"), Line("M31 28 V-30"),
            Fill("M29 -34 L50 -40 V-26 L29 -20 Z", 2)};
  case Note:                                                                                      // music.note
    return {Fill("M7 30 C7 40 -4 47 -14 47 C-24 47 -31 41 -31 33 C-31 23 -21 16 -9 16 C0 16 7 21 7 30 Z"), Line("M3 30 V-36"), Fill("M1 -41 L29 -48 V-30 L1 -23 Z", 2.5f)};
  case Mic:                                                                                       // music.mic
    return {Line(Disc(20, -20, 25)), Line("M-4 -13 L-41 33 C-45 38 -44 42 -42 43 C-40 46 -36 45 -32 42 L13 4"), Line("M5 -36 C6 -16 16 -6 36 -5", 0.8f)};
  case Stack: return {Line(Box(-44, -20, 88, 64, 13)), Line("M-34 -33 H34 M-25 -46 H25", 0.85f)};   // square.stack
  case StackFill: return {Fill(Box(-48, -24, 96, 72, 15)), Line("M-34 -35 H34 M-25 -48 H25", 0.85f)};
  case Person:                                                                                    // person
    return {Line("M-18 -23 C-18 -35 -10 -44 0 -44 C10 -44 18 -35 18 -23 C18 -11 10 -1 0 -1 C-10 -1 -18 -11 -18 -23 Z"),
            Line("M-38 35 C-38 24 -24 12 0 12 C24 12 38 24 38 35 C38 41 35 43 30 43 H-30 C-35 43 -38 41 -38 35 Z")};
  case ClockFill: return {Fill(Disc(0, 0, 50)), Cut("M0 -30 V2 H-22", 0.9f)};                      // clock.fill
  case History:                                                                                   // clock.arrow.circlepath
    return {Line("M-33 -25 A 41 41 0 1 1 -39 13"), Fill("M-45 -37 V-12 H-20 Z", 2.5f), Line("M1 -23 V2 L19 12", 0.95f)};
  case Books:                                                                                     // books.vertical.fill
    return {Fill(Box(-50, -43, 23, 86, 5) + Box(-22, -43, 23, 86, 5)), Fill("M11 -35 L25 -39 L45 34 L31 38 Z", 4), Cut("M-54 -24 H4 M-54 24 H4", 0.5f), Cut("M8 -14 L34 -21 M18 24 L44 17", 0.5f)};
  case ListBullet: return {Fill(Disc(-44, -30, 6.5f) + Disc(-44, 0, 6.5f) + Disc(-44, 30, 6.5f)), Line("M-23 -30 H48 M-23 0 H48 M-23 30 H48")}; // list.bullet
  case QuoteBubble:                                                                               // quote.bubble.fill
    return {Fill(Box(-52, -44, 104, 76, 17) + "M-27 30 V46 C-27 51 -23 52 -20 49 L2 30 Z"), Hole(Quote(-17, -13, 10.5f) + Quote(18, -13, 10.5f))};
  case QuoteText: return {Fill(Quote(-41, -27, 8.5f) + Quote(-17, -27, 8.5f)), Line("M6 -30 H50 M6 -9 H50 M-49 13 H50 M-49 35 H26", 0.95f)}; // text.quote
  case Ellipsis: return {Fill(Disc(-32, 0, 8.6f) + Disc(0, 0, 8.6f) + Disc(32, 0, 8.6f))};          // ellipsis
  case EllipsisCircle: return {Line(Disc(0, 0, 45.6f)), Fill(Disc(-21, 0, 6.6f) + Disc(0, 0, 6.6f) + Disc(21, 0, 6.6f))}; // ellipsis.circle
  case Plus: return {Line("M0 -36 V36 M-36 0 H36")};                                              // plus
  case Pencil:                                                                                    // pencil
    return {Fill("M-25 14 L17 -28 L28 -17 L-14 25 Z", 3), Fill("M-39 39 L-33 22 L-22 33 Z", 2.5f), Fill("M25 -36 L29 -40 Q33 -43 37 -40 L40 -37 Q43 -33 40 -29 L36 -25 Z", 3)};
  case Trash:                                                                                     // trash
    return {Line("M-40 -32 H40 M-15 -32 V-38 Q-15 -47 -6 -47 H6 Q15 -47 15 -38 V-32 M-31 -32 L-27 37 Q-26 47 -16 47 H16 Q26 47 27 37 L31 -32"),
            Line("M0 -15 V30 M-14 -15 L-12.5 30 M14 -15 L12.5 30", 0.75f)};
  case MinusCircle: return {Line(Disc(0, 0, 45.6f)), Line("M-21 0 H21")};                           // minus.circle
  case Checkmark: return {Line("M-29 5 L-8 31 L30 -31", 1.1f)};                                    // checkmark
  case CheckCircleFill: return {Fill(Disc(0, 0, 50)), Cut("M-20 3 L-5 21 L21 -20", 1.05f)};         // checkmark.circle.fill
  case Xmark: return {Line("M-30 -30 L30 30 M30 -30 L-30 30")};                                   // xmark
  case ChevronLeft: return {Line("M15 -32 L-17 0 L15 32", 1.1f)};
  case ChevronRight: return {Line("M-15 -32 L17 0 L-15 32", 1.1f)};                               // chevron.right
  case ChevronDown: return {Line("M-34 -16 L0 17 L34 -16", 1.1f)};                                // chevron.down
  case ChevronUpDown: return {Line("M-21 -13 L0 -35 L21 -13 M-21 13 L0 35 L21 13", 1.1f)};        // chevron.up.chevron.down
  case ArrowUpRight: return {Line("M-28 28 L28 -28 M-15 -30 H30 V15", 1.05f)};                    // arrow.up.right
  case ArrowToTop: return {Line("M-34 -43 H34 M0 44 V-22 M-27 3 L0 -25 L27 3")};                  // arrow.up.to.line
  case ArrowClockwise: return {Line("M31 -24 A 39 39 0 1 0 39 5"), Fill("M43 -41 V-14 H16 Z", 2.5f)}; // arrow.clockwise
  case Sync:                                                                                      // arrow.triangle.2.circlepath
    return {Line("M-41 -9 A 42 42 0 0 1 32 -27 M41 9 A 42 42 0 0 1 -32 27"), Fill("M45 -39 V-13 H19 Z M-45 39 V13 H-19 Z", 2.5f)};
  case PlayNext:                                                                                  // text.line.first.and.arrowtriangle.forward
    return {Fill("M-47 -39 L-30 -28 L-47 -17 Z", 3), Line("M-13 -28 H48 M-49 0 H48 M-49 28 H48")};
  case AddToQueue: return {Line("M-49 -30 H42 M-49 -3 H6 M-49 24 H-4"), Line("M31 1 V41 M11 21 H51")}; // text.badge.plus
  case ThumbsDown:                                                                                // hand.thumbsdown
    return {Line("M-22 -30 C-9 -39 5 -42 20 -41 C32 -40 38 -34 37 -27 C43 -23 44 -15 40 -10 C46 -5 45 4 39 8 C39 15 34 20 26 20 H8 C11 28 13 34 12 41 C11 49 0 49 -3 42 C-8 30 -14 19 -22 12"),
            Line("M-29 -31 C-21 -17 -21 0 -29 13 H-39 C-49 0 -49 -17 -39 -31 Z", 0.95f)};
  case Infinity:                                                                                  // infinity
    return {Line("M0 0 C12 -17 22 -25 33 -25 C47 -25 57 -14 57 0 C57 14 47 25 33 25 C22 25 12 17 0 0 C-12 -17 -22 -25 -33 -25 C-47 -25 -57 -14 -57 0 C-57 14 -47 25 -33 25 C-22 25 -12 17 0 0 Z", 1.05f)};
  case CloudSlash: return {Line(kCloud), Cut("M-42 -44 L42 38", 3), Line("M-42 -44 L42 38")};      // icloud.slash
  case CloudWarning: return {Line(kCloud), Line("M-1 -20 V2"), Fill(Disc(-1, 15, 5.6f))};         // exclamationmark.icloud
  case WarningCircle: return {Line(Disc(0, 0, 45.6f)), Line("M0 -24 V5"), Fill(Disc(0, 21, 5.8f))}; // exclamationmark.circle
  case WarningFill: return {Fill("M0 -39 L46 38 H-46 Z", 7), Cut("M0 -13 V10", 1), Hole(Disc(0, 25, 6))}; // exclamationmark.triangle.fill
  case WifiWarning:                                                                               // wifi.exclamationmark
    return {Line("M-54 -11 A 76 76 0 0 1 54 -11", 1.1f), Line("M-35 9 A 50 50 0 0 1 35 9", 1.1f), Cut("M0 -17 V44", 3.2f), Line("M0 -14 V18", 1.1f), Fill(Disc(0, 36, 6.6f))};
  case LockWarning:                                                                               // lock.trianglebadge.exclamationmark
    return {Line("M-32 -9 V-24 A 19 19 0 0 1 6 -24 V-9 M-39 -9 H13 Q20 -9 20 -2 V36 Q20 43 13 43 H-39 Q-46 43 -46 36 V-2 Q-46 -9 -39 -9 Z"), Hole("M28 -14 L66 54 H-10 Z"),
            Fill("M28 6 L50 44 H6 Z", 4), Cut("M28 18 V30", 0.75f), Hole(Disc(28, 39, 3.6f))};
  case Server:                                                                                    // server.rack
    return {Line(Box(-46, -43, 92, 25, 7) + Box(-46, -12.5f, 92, 25, 7) + Box(-46, 18, 92, 25, 7), 0.85f), Fill(Disc(31, -30.5f, 4) + Disc(31, 0, 4) + Disc(31, 30.5f, 4)),
            Line("M-32 -30.5 H4 M-32 0 H4 M-32 30.5 H4", 0.6f)};
  case Asterisk: return {Line("M0 -38 V38 M-33 -19 L33 19 M33 -19 L-33 19", 1.05f)};              // asterisk
  case Menu: return {Line("M-42 -27 H42 M-42 0 H42 M-42 27 H42")};
  case Sidebar: return {Line(Box(-50, -38, 100, 76, 14)), Line("M-18 -38 V38"), Line("M-37 -20 H-31 M-37 -6 H-31 M-37 8 H-31", 0.7f)}; // sidebar.left
  case House:                                                                                     // house
    return {Line("M-50 2 L-4 -38 Q0 -41 4 -38 L50 2"), Line("M-34 -8 V34 Q-34 41 -27 41 H27 Q34 41 34 34 V-8"), Line("M-11 40 V19 Q-11 15 -7 15 H7 Q11 15 11 19 V40"), Fill("M27 -36 H37 V-14 L27 -23 Z", 1.5f)};
  case Globe: return {Line(Disc(0, 0, 45.6f)), Line("M0 -45 C-27 -25 -27 25 0 45 C27 25 27 -25 0 -45 M-45 0 H45 M-38 -24 Q0 -14 38 -24 M-38 24 Q0 14 38 24", 0.8f)}; // globe
  case Clock: return {Line(Disc(0, 0, 45.6f)), Line("M0 -29 V2 H-20")};                             // clock
  // The som mark, from the website's Logo.tsx by way of Mark.swift: 740 × 970 with its origin at 290,150.
  case Mark:
    return {Fill("M-30.1031 -18.5567 C-30.1031 -34.5361 -6.1856 -48.4536 10.3093 -48.4536 C22.6804 -48.4536 32.9897 -40.7216 32.9897 -30.9278 C32.9897 -22.1649 25.7732 -16.2887 15.4639 -16.2887 "
                 "C6.1856 -16.2887 -4.1237 -22.8866 -8.7629 -22.6804 C-14.433 -22.4742 -17.8351 -19.0722 -17.8351 -14.433 C-17.8351 -6.701 -8.2474 -2.5773 -1.0309 0.5155 "
                 "C14.433 7.2165 29.3814 17.0103 29.3814 29.8969 C29.3814 41.7526 17.5258 48.4536 2.5773 48.4536 C-18.5567 48.4536 -36.8041 32.4742 -36.8041 18.5567 "
                 "C-36.8041 10.8247 -29.8969 5.4639 -22.1649 5.4639 C-13.4021 5.4639 -8.7629 10.8247 -5.1546 17.0103 C-1.5464 23.1959 0.5155 27.8351 4.6392 27.8351 "
                 "C8.2474 27.8351 10.8247 25.2577 10.8247 21.134 C10.8247 14.9485 6.1856 7.732 -2.0619 4.6392 C-14.433 -1.0309 -30.1031 -5.6701 -30.1031 -18.5567 Z "
                 "M20.6186 -13.6082 C27.8351 -13.6082 36.5979 -6.701 36.5979 2.5773 C36.5979 7.732 34.0206 12.0619 30.4124 12.0619 C27.8351 12.0619 25.2577 9.7938 22.6804 7.732 "
                 "C16.4948 2.5773 11.0309 -1.0309 11.0309 -6.701 C11.0309 -10.8247 14.9485 -13.6082 20.6186 -13.6082 Z")};
  case Minimize: return {Line("M-50 0 H50", 0.8f)};
  case Maximize: return {Line("M-46 -46 H46 V46 H-46 Z", 0.8f)};
  case Restore: return {Line("M-48 -24 H24 V48 H-48 Z M-24 -24 V-48 H48 V24 H24", 0.8f)};
  case Close: return {Line("M-46 -46 L46 46 M46 -46 L-46 46", 0.8f)};
  case Count: break;
  }
  return {};
}

} // namespace

const std::vector<Op>& Ops(type::Icon icon) {
  static std::array<std::vector<Op>, (size_t)type::Icon::Count> all;
  std::vector<Op>& ops = all[(size_t)icon];
  if (ops.empty()) ops = Make(icon);
  return ops;
}

} // namespace som::icons
