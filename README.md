# som for Windows

A native desktop preview of [som](https://som.vufh.dev), the lightweight music app. The interface is
Dear ImGui on DirectX 11, drawn in som's own language: near-black grounds, one white ink at measured
opacities, an accent colour you choose (white unless you change it), Inter, hairline borders and a
violet aurora drifting across the top. Every colour, size
and text style comes from som's design system in [`design/`](design/README.md), whose tokens also
generate the Swift and CSS used by som for Mac, iPhone and the web.

The window follows the design reference: a sidebar (Home, Discover, Artists, Library, Settings, Log
out), a top bar with search and your account, page chips, a two-column **For you** list and **Your
library** cards on Home, a now-playing panel with Up next on the right (it folds away in narrow
windows), and the transport bar along the bottom.

## What it does

- **Real catalog.** Search, album pages, artist pages and charts come from Apple's
  [iTunes Search API](https://performance-partners.apple.com/search-api) and the Apple Music RSS
  charts (no key needed): real titles, artists, albums, artwork, track and disc numbers, lengths,
  release dates, genres, explicit flags and copyright lines, for the storefront of your Windows region.
- **Playback from your own music server.** Songs stream from the listener's own
  [Navidrome](https://www.navidrome.org) (or other OpenSubsonic) server, which som matches to the
  catalog by title, artist and length. Whatever the server doesn't have is left out. som decodes the
  sound with Windows' own Media Foundation; what Windows can't decode (Opus, Vorbis) the server is
  asked to send as a 320 kbps MP3. No song is saved to disk.
- **Your music.** Liked songs and recently played are kept with full metadata in
  `%APPDATA%\som\library.json`; volume and the other settings in `settings.ini`. "Remove from
  Recently Played" in a song's or album's menu forgets one, and **Clear** on the Recently played page
  forgets them all. Neither touches liked songs.
- **Accent colour.** Settings offers the same eight as som for Mac and iPhone: white, red, orange,
  yellow, green, blue, purple and pink. It colours the current song, likes, the play control, sliders
  and highlights, and is saved as `accent=` under `[appearance]` in `settings.ini`.
- **Lyrics.** Synced where they exist, from [LRCLIB](https://lrclib.net). When it has no entry with
  exactly the catalog's title, artist and length, som searches with the title cleaned of "(Remix)",
  "[feat. …]" and the like, then with the original title, and takes the result closest in length.
- **Editable queue.** Drag upcoming songs to a new position; the insertion line shows where they
  will land. Click the × to remove an entry, or right-click to play it now, move it or remove it.
  It works the same in the full player.
  Duplicate songs can be edited independently, without interrupting the current song.
- **For you.** Home's first list is the top songs of the artists you play, taken in turn and leaving
  out what you just heard. Until you have listening history it shows your region's top songs.
- **Your library.** Liked Songs, Recently Played, Albums and Artists cards lead to each collection;
  Artists gathers everyone in your liked and recent songs. Up to 40 distinct recently played albums
  are saved, newest first, across app restarts, and show on Home as **Jump back in**, with **Recent
  songs** below them. Discover holds the full charts.
- **Full player with full-screen lyrics.** As in som for Mac (`som-mac/MacNowPlaying.swift` in
  [som-ios](https://github.com/vufhq/som-ios)): click the cover in the now-playing panel or the
  transport bar, or the expand button at the right of the transport, for a full-window player with the cover blurred into the
  backdrop, the cover and controls on the left and large synced lyrics on the right. Lines dim and
  soften with distance from the current one; click a line to seek, scroll to read ahead (following
  resumes after a few seconds). The toggle at the bottom right swaps the lyrics for Up next. F11
  opens it full screen; Esc closes it.
- **Automatic updates.** som checks `https://som.vufh.dev/desktop/latest.json` shortly after launch
  and every six hours. A newer version's installer downloads in the background and is used only if
  its SHA-256 matches the manifest; it then installs silently when you quit, or straight away (and
  reopens som) from "Restart" at the foot of the sidebar. Settings checks by hand ("Check now") and
  turns background checks off (saved as `automatic=0` under `[update]` in `settings.ini`).

## How it fits together

```text
ImGui UI (C++)
  ├─ catalog.cpp ── WinHTTP ──▶ itunes.apple.com, rss.marketingtools.apple.com   (metadata, artwork)
  ├─ music_server.cpp ─ WinHTTP ─▶ your music server                           (what it has)
  ├─ catalog.cpp ── WinHTTP ──▶ lrclib.net                                      (lyrics)
  └─ audio_host.cpp ── WinHTTP ──▶ your music server ──▶ Media Foundation ──▶ WASAPI   (sound)
```

- `src/main.cpp`: borderless Win32 window (snap, shadow and resize kept), DirectX 11, the render loop.
  It draws at the refresh rate only while you interact, about 30 fps while music plays, and otherwise
  sleeps.
- `src/ui.cpp`: the sidebar, the top bar (search, account), the Home / Discover / Artists / Library /
  Search / Album / Artist / Liked / Recently played views, the now-playing panel, the queue and lyrics
  drawers, the song, album, queue and account menus, Settings, the transport bar and the full player.
- `src/theme.h` and `src/som_tokens.h`: the design tokens, generated from `design/tokens.json` by
  `node design/build.mjs`, and the chosen accent; `src/draw.cpp` draws the icons and the aurora.
- `src/update.cpp`: the update manifest check, the verified background download and the silent
  install at exit.
- `src/catalog.cpp`: iTunes search, lookups and charts, and LRCLIB lyrics. `src/artwork.cpp`: artwork downloaded,
  decoded with WIC and kept as GPU textures. `src/net.cpp`: WinHTTP on a small worker pool.
- `src/player.cpp`: the queue (shuffle, repeat, play next) and playback; `src/audio_host.cpp`: the host
  it drives with JSON commands. Below that, `src/song_stream.cpp` reads a song over HTTP ranges,
  `src/audio_track.cpp` finds its place and decodes it, `src/audio_player.cpp` keeps it going and
  `src/speakers.cpp` is Windows' sound output. `src/library.cpp`: liked and recent.
- `src/music_server.cpp` and `src/server_index.cpp`: the listener's server, its home and away
  addresses, and the list of songs it has. `src/account.cpp` and `src/playlist_store.cpp`: the som
  account, and its playlists, kept on this PC and synced. `src/listening_log.cpp`, `src/recommender.cpp`
  and `src/autoplay.cpp`: what was skipped or heard out, and the picks made from it. `src/app_model.cpp` wires everything together.

Set `SOM_UPDATE_URL` to point the app at another update manifest (plain `http` is accepted only for
`localhost`). Builds that weren't installed by the installer only look for updates when it is set.
`SOM_PROFILE_DIR` keeps everything som saves in a folder of your choosing, for trying things out.

Shortcuts (media keys work too):

| Keys | |
| --- | --- |
| Space | Play or pause |
| ← → | Back or forward 5 seconds |
| Ctrl+← → | Previous or next song |
| Ctrl+↑ ↓, Ctrl+Shift+↓ | Volume, mute |
| Ctrl+Shift+S, Ctrl+Shift+R | Shuffle, repeat |
| L | Like the current song |
| Ctrl+Shift+L, Ctrl+Shift+U | Lyrics, Up next |
| Ctrl+Shift+F, F11 | Full player, in the window or full screen |
| Ctrl+1 to Ctrl+4 | Home, Discover, Artists, Library |
| Ctrl+F, Ctrl+, | Search, Settings |
| Alt+← →, mouse side buttons | Back, forward |
| Esc | Close the open menu, dialog, full player or drawer |

## Build

One-time setup (Windows 10/11, x64):

```powershell
winget install Microsoft.VisualStudio.2022.BuildTools --override "--quiet --wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
winget install Kitware.CMake
winget install NSIS.NSIS
```

som signs in through a Supabase project. Copy `config/supabase.example.conf` to `config/supabase.conf`
(not committed) and fill in the project ref and publishable key. Without that file som still builds,
and says it isn't connected to an account service.

Then:

```powershell
./build.ps1                 # build\Release\som.exe, dist\som-setup-<version>.exe and dist\latest.json
./build.ps1 -SkipInstaller  # just the app
```

To ship an update, raise the version in `CMakeLists.txt`, run `./build.ps1`, then upload
`dist\som-setup-<version>.exe` and `dist\latest.json` together to `https://som.vufh.dev/desktop/`
(for example the site's `public/desktop/` folder). `-UpdateBaseUrl` changes where the manifest says
the installer lives; `-ReleaseNotes` fills its `notes`. Installed copies pick the update up on their
next check.

The installer is per-user (no admin prompt) and adds a Start menu entry and an uninstaller. It is unsigned, so SmartScreen warns on first run.
Upgrades close som and uninstall previous per-user versions (including a previous custom install
directory) before installing the new build. Your library and settings are preserved. The build always
refreshes the bundled fonts, even if the native executable did not need recompiling.

`tools/make-icon.ps1` regenerates `resources/som.ico` from the mark.

Regression tests for the queue, playback, headless drag/remove interaction, history, settings, lyrics,
the full player and updates (isolated temporary profile, no network requests):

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
| Inter | 4.1 | SIL Open Font License 1.1 | `third_party/inter` |

Catalog data and artwork are Apple's, shown through the iTunes Search API; songs belong to their
rights holders.
