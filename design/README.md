# som design system

One set of tokens for som on Windows, Mac and phone. `tokens.json` is the source; every platform's
values are generated from it, so a colour or a size changes in one place.

```text
design/tokens.json ──node design/build.mjs──▶ design/dist/som_tokens.h    Windows (Dear ImGui)
                                           ├─▶ design/dist/SomTokens.swift Mac and iPhone (SwiftUI)
                                           └─▶ design/dist/som-tokens.css  website, web views
```

Edit `tokens.json`, then run `node design/build.mjs` (Node 18+, no packages). `--check` exits 1 when
a generated file is out of date, for CI. The file uses the token-list shape of the design-system page,
so the same file can be uploaded there unchanged.

## Using it

**Windows.** Add `dist/som_tokens.h` to the project. Colours are `som::tokens::color::kInk` and friends
(ImU32); lengths are logical pixels, multiplied by the DPI scale; `type::kDisplay` holds the size, line
height, weight, tracking and font file of each text style. som for Windows itself no longer uses these:
it follows the Mac app, and its values are in `src/look.h`, from the Mac's `Theme.swift`.

**Mac and iPhone.** Add `dist/SomTokens.swift` and the three Inter files (`third_party/inter`) to the
target, and register the fonts (`UIAppFonts` on iOS, `ATSApplicationFontsPath` on macOS).

```swift
Text("For you").somText(SomTokens.Typography.display)
  .foregroundStyle(SomTokens.Colors.ink)
RoundedRectangle(cornerRadius: SomTokens.Radius.lg).fill(SomTokens.Colors.surface1)
withAnimation(SomTokens.Easing.standard()) { selected = tab }
```

**Web.** Load `dist/som-tokens.css` (with a `fonts/` folder beside it) and use the custom properties
(`var(--surface-2)`, `var(--radius-full)`) and the text classes (`.display`, `.meta`).

## The rules

- **One ink.** All text and glyphs are white at three strengths: `ink` for titles and anything
  selected, `ink-secondary` for artists, meta lines and resting controls, `ink-tertiary` for
  footnotes. Only the accent colours state.
- **One accent, the listener's choice.** White by default, so som looks as it always has; Settings on
  every platform offers the eight `accent-*` colours. It marks the current song (its title, its
  number and a 10% wash behind the row), likes, controls that are switched on, slider fills, the
  primary button and the play control. Glyphs on it are `ink-on` for white, orange, yellow and green,
  and `ink` for red, blue, purple and pink. Never hard-code white for one of these; ask for the accent.
- **Violet is light, not paint.** `violet` and its three companions appear only as the aurora (the
  smoke across the top of a screen, a wisp in a corner) and on the Recently Played card. Never on
  text, an icon or a control.
- **Surfaces climb in four steps** over the near-black `bg`: `surface-1` for the panels and bars,
  `surface-2` for resting chips and fields, `surface-3` for the selected nav item, `surface-4` for
  the selected chip only. Regions are separated by `line-subtle` hairlines, controls framed by
  `line`.
- **Round things are pills.** Chips, the search field, buttons, the avatar and every play control
  use `radius-full`; cards use `radius-lg`, the now-playing panel `radius-xl`, artwork in rows
  `radius-sm`.
- **The play control is a disc in the accent** (a white disc with a dark glyph by default): 48 in the
  transport, 44 in the panel, 40 on phone.
- **Type is Inter** in the styles of `type`: `display` for section headings in sentence case,
  `body-strong` for song titles, `meta` for the line under them, joined with " • ". No uppercase
  tracked labels.

## Layouts

**Desktop (Windows, Mac).** Sidebar (`layout-sidebar`, 216): wordmark, Home, Discover, Artists,
Library, then Settings and Log out. Top bar (`layout-topbar`, 76): search field, account. Content
(gutter `layout-gutter`, 40): page chips, then sections; For you splits into two columns from
`layout-two-columns`. Now-playing panel (`layout-panel`, 296) on the right with cover, progress,
transport and Up next; it folds away below `layout-panel-min-window` and the transport's top edge
becomes the progress line. Transport (`layout-transport`, 88) across the bottom.

**Phone.** Header: wordmark, search, avatar. Chips scroll sideways under it. Sections stack in one
column at `layout-phone-margin`; library cards scroll sideways. The mini player
(`layout-phone-mini-player`) sits above the tab bar (Home, Explore, Search, Library) with its
progress line along its bottom edge.
