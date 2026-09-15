# som for Windows

A native desktop preview of [som](https://som.vufh.dev), the lightweight music app. The interface is
Dear ImGui on DirectX 11, drawn in som's own language: near-black grounds, one white ink at measured
opacities, Inter, hairline borders and the fluid "s" mark.

## What it does

- **Real catalog.** Search, album pages, artist pages and charts come from Apple's
  [iTunes Search API](https://performance-partners.apple.com/search-api) and the Apple Music RSS
  charts (no key needed): real titles, artists, albums, artwork, track and disc numbers, lengths,
  release dates, genres, explicit flags and copyright lines, for the storefront of your Windows region.
- **Playback through the official YouTube player.** Each song is matched to its official YouTube
  upload by som's API (`GET https://som.vufh.dev/api/match`, in the site repo), which runs jume's
  ranked `@vufh/youtube-music` search with the YouTube key kept on the server. The app then plays that
   video with jume's `@vufh/youtube-player` in a non-visible embedded WebView2. Like the live demo,
   the visible player uses album artwork, track details, a waveform, and custom transport controls.
   No audio is extracted or downloaded.
- **Your music.** Liked songs and recently played are kept with full metadata in
  `%APPDATA%\som\library.json`; volume in `settings.ini`.
- **Editable queue.** Drag upcoming songs to a new position; the insertion line shows where they
  will land. Click the × to remove an entry, or right-click for move up/down and removal.
  Duplicate songs can be edited independently, without interrupting the current song.
- **Recently played albums.** Home shows your latest albums; Recently played shows the full album
  history alongside songs. Up to 40 distinct albums are saved, newest first, across app restarts.

## How it fits together

```text
ImGui UI (C++)
  ├─ catalog.cpp ── WinHTTP ──▶ itunes.apple.com, rss.applemarketingtools.com   (metadata, artwork)
  ├─ player.cpp  ── WinHTTP ──▶ som.vufh.dev/api/match ──▶ YouTube Data API      (which video)
  └─ player.cpp  ── web messages ──▶ web/player.js ──▶ YouTube IFrame player      (playback)
```

- `src/main.cpp`: borderless Win32 window (snap, shadow and resize kept), DirectX 11, the render loop.
  It draws at the refresh rate only while you interact, about 30 fps while music plays, and otherwise
  sleeps.
- `src/ui.cpp`: title bar, sidebar with search and now-playing artwork, the Home / Search / Album /
  Artist / Liked / Recently played views, the queue drawer, the song menu and the transport bar.
- `src/catalog.cpp`: iTunes search, lookups and charts. `src/artwork.cpp`: artwork downloaded,
  decoded with WIC and kept as GPU textures. `src/net.cpp`: WinHTTP on a small worker pool.
- `src/player.cpp`: the queue (shuffle, repeat, play next), matching (with fallback to the next-best
  upload when YouTube refuses to embed one) and the page protocol. `src/library.cpp`: liked and recent.
- `src/webview.cpp`: WebView2 host. The page is served from a virtual `https://som-player.example`
  origin mapped to `web/`, so the YouTube embed gets a proper origin and referrer.

Set `SOM_API_BASE` to point the app at another deployment of the site (a preview, or `vercel dev`).
The page and match results are logged to `%LOCALAPPDATA%\som\player.log`.

Shortcuts: Space play/pause, ← → seek 5 s, Ctrl+← → previous/next, Ctrl+↑ ↓ volume, L like,
Ctrl+F search, Alt+← → (or the mouse side buttons) back/forward, Esc closes the queue. Media keys work.

## Build

One-time setup (Windows 10/11, x64):

```powershell
winget install Microsoft.VisualStudio.2022.BuildTools --override "--quiet --wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
winget install Kitware.CMake
winget install NSIS.NSIS
```

Then:

```powershell
./build.ps1                 # build\Release\som.exe and dist\som-setup-<version>.exe
./build.ps1 -SkipInstaller  # just the app
```

The installer is per-user (no admin prompt), adds a Start menu entry and an uninstaller, and checks for
the WebView2 Runtime (it ships with Windows 11). It is unsigned, so SmartScreen warns on first run.
Upgrades close som and uninstall previous per-user versions (including a previous custom install
directory) before installing the new build. Your library and settings are preserved. The build always
refreshes the bundled player page and fonts, even if the native executable did not need recompiling.

`tools/make-icon.ps1` regenerates `resources/som.ico` from the mark.

Queue, headless drag/remove interaction, and album-history regression tests (isolated temporary
library, no network requests):

```powershell
cmake -S . -B build -DSOM_BUILD_TESTS=ON -DSOM_TEST_ASAN=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

The optional AddressSanitizer check requires the Visual Studio C++ AddressSanitizer component.
Use `-DSOM_TEST_ASAN=OFF` for ordinary regression tests. MSVC does not support UndefinedBehaviorSanitizer.

After a Release build, `./tests/installer_smoke.ps1` tests a legacy custom-path upgrade, same-path
reinstall, payload hashes, and uninstall using isolated temporary folders and test registry keys.

## Third-party

| Component | Version | License | Where |
| --- | --- | --- | --- |
| Dear ImGui | 1.91.8 | MIT | `third_party/imgui` |
| Microsoft.Web.WebView2 SDK | 1.0.4191.47 | BSD-3-Clause (see `third_party/webview2/LICENSE.txt`) | `third_party/webview2` |
| Inter | 4.1 | SIL Open Font License 1.1 | `third_party/inter` |
| @vufh/youtube-player | 0.1.0 | MIT | `web/youtube-player.js`, vendored from the jume project (`packages/player/dist`) |

Catalog data and artwork are Apple's, shown through the iTunes Search API; songs belong to their
rights holders.
