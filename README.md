# som for Windows

The Windows version of [som](https://som.vufh.dev), a music player for your own music server. It does what
[som for Mac](https://github.com/vufhq/som-ios) does and looks the way it looks, written in C++20 with Dear ImGui,
DirectWrite and DirectX 11.

It was ported from `vufhq/som-ios` at commit **`1acd3a1`** (branch `fix/mac-full-player`).
[`docs/mac-parity.md`](docs/mac-parity.md) lists every feature and screen of the Mac app, where it lives here, how it
was checked, and what is different and why.

## What it does

- **Plays from your own music server.** Songs stream from your [Navidrome](https://www.navidrome.org), or another
  OpenSubsonic server that takes API keys, and from nowhere else. Give it a home address and, if you like, an `https://`
  address for everywhere else: som uses home when it answers and carries on through the other when you leave, from the
  same moment in the song. What Windows can't decode (Opus, Vorbis) the server is asked to send as a 320 kbps MP3. No song
  is saved to disk.
- **The catalog.** Search, charts, album and artist pages come from Apple's
  [iTunes Search API](https://performance-partners.apple.com/search-api) and the Apple Music charts, for the storefront of
  your Windows region. som matches them to your server by title, artist and length. Lists show what the server has;
  search shows the rest greyed out.
- **A som account**, by invitation, with playlists that sync between your devices. Changes made offline are sent later.
- **Home, Explore, Liked Songs, Recently Played, Albums and Artists**, with For you, new music, genres and decades.
- **Autoplay.** When the queue runs out som keeps going with songs like those you chose, learning from what you skip.
  "Not interested" leaves a song or an artist out. What it learns stays on this PC.
- **Lyrics**, synced where [LRCLIB](https://lrclib.net) has them, beside the page or in the full player.
- **Eight accent colours**, a full player, a queue you can drag into order, and Windows' own media controls and media keys.
- **Automatic updates.** som checks `https://som.vufh.dev/desktop/latest.json` shortly after launch and every six hours. A
  newer version's installer downloads in the background and is used only if its SHA-256 matches; it installs when you quit,
  or straight away from "Restart". Settings turns this off, or checks at once.

## Shortcuts

The menu at the left of the title bar has them all. Media keys work too.

| Keys | |
| --- | --- |
| Space | Play or pause |
| Ctrl+← → | Previous or next song |
| ← → | Back or forward 5 seconds |
| Ctrl+↑ ↓, Ctrl+Shift+↓ | Volume, mute |
| L, Ctrl+L | Like the current song |
| Ctrl+Shift+S, Ctrl+Shift+R | Shuffle, repeat |
| Ctrl+Shift+L, Ctrl+Shift+U | Lyrics, Up next |
| Ctrl+Shift+F | Full player |
| F11 | Full screen |
| Ctrl+1 to Ctrl+7 | Home, Explore, Search, Liked Songs, Recently Played, Albums, Artists |
| Ctrl+F | Search |
| Ctrl+N | New playlist |
| Ctrl+, | Settings |
| Alt+← →, mouse side buttons | Back, forward |
| Esc | Close the full player, the panel or whatever is open |

While you type, only Ctrl+F and Esc do anything.

## What it keeps

| Where | What |
| --- | --- |
| `%APPDATA%\som\library.json` | Liked songs and history, in the Mac's format |
| `%APPDATA%\som\listening.json`, `hidden.json` | What autoplay learns from, and what you hid |
| `%APPDATA%\som\accounts\<id>\playlists.json` | Each account's playlists, for when you are offline |
| `%APPDATA%\som\settings.ini` | Volume, the server's addresses, the accent colour and where the window was |
| `%LOCALAPPDATA%\som\secrets` | The server's key, any access token and the account's session, encrypted for your Windows user |
| `%LOCALAPPDATA%\som\server-songs.json` | The list of songs on your server |
| `%LOCALAPPDATA%\som\cache` | Catalog answers and covers, up to 128 MB |

Updating keeps all of it. Uninstalling keeps everything but the last two.

## How it fits together

```text
main.cpp   the window, Direct3D, and when to draw
  ui/      every screen, the menus and the player bar          (som_ui)
    type, icons, smoke, seersucker, gpu, backdrop: the look    (som_look)
  app_model.cpp   everything behind the screens, wired together (som_core)
    catalog, lyrics            ──▶ itunes.apple.com, rss.marketingtools.apple.com, lrclib.net
    account, playlist_store    ──▶ the som account service (Supabase)
    music_server, server_index ──▶ your music server
    player ── audio_host ── audio_player ── song_stream ──▶ your music server
                                 └─ audio_track (Media Foundation), speakers (WASAPI)
```

- **One thread.** Everything but decoding, the network's own threads and slow file work happens on the window's thread.
  Services are written as coroutines (`src/async.h`), much as the Swift ones are with `async` and `await`.
- **`src/ui/`** has a file for each screen. `kit` holds what they are made of, `window` puts them together, and
  `commands` holds the shortcuts and the menu.
- **`src/player.cpp`** is the queue; it drives `audio_host.cpp` with small JSON commands. `now_playing.cpp` and
  `system_controls.cpp` show the song in Windows' media controls.
- **`src/music_server.cpp`** decides where your key may go: plain `http://` only to private addresses, and the
  access token only to the away address. `server_index.cpp` is the list of songs the server has.
- **`src/net.cpp`** is asynchronous WinHTTP. Each kind of server has rules of its own there.
- **`src/type.cpp`** lays text out with DirectWrite, so every script is drawn properly. Dear ImGui draws the shapes and
  the text fields. `src/shaders/` holds the smoke, the genre cards and glass.
- It draws only when something moves or happens: a still, covered or minimised window costs nothing.

[`design/`](design/README.md) is som's older design system, shared with the website. This app takes its colours and sizes
from the Mac app instead, in `src/look.h`.

## Build

One-time setup (Windows 10/11, x64):

```powershell
winget install Microsoft.VisualStudio.2022.BuildTools --override "--quiet --wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
winget install Kitware.CMake
winget install NSIS.NSIS
```

som signs in through a Supabase project. Copy `config/supabase.example.conf` to `config/supabase.conf`
(not committed) and fill in the project ref and publishable key. Without that file som still builds, but says it isn't
connected to an account service and goes no further. Anything other than a publishable key is refused.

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
directory) before installing the new build. The uninstaller also removes the `WebView2` folder of versions that
played songs from YouTube.

`tools/make-icon.ps1` regenerates `resources/som.ico` from the mark.

## Tests

```powershell
./tests/run.ps1               # builds and runs all of them
./tests/run.ps1 -Asan         # again with AddressSanitizer (its Visual Studio component is needed)
./tests/run.ps1 -Only player  # one group
./tests/installer_smoke.ps1   # after ./build.ps1 -SkipInstaller: upgrade, reinstall and uninstall, under test names
```

They include the Mac app's own tests, under nearly the same names. None of them needs the internet, a music server or an
account: `tests/fake_*.cpp` stand in for those. The `ui_*` groups work the real interface without a window; with
`SOM_PICTURES=<folder>` they keep a picture of every screen they look at.

To try the app by hand without a server, build the tests, then:

```powershell
build\tests\tests\Release\som_fake_server.exe --profile C:\temp\som-try   # a music server and account service on this PC
$env:SOM_PROFILE_DIR = 'C:\temp\som-try'; $env:SOM_FAKE_ACCOUNT_PORT = 4534
build\tests\Release\som.exe                                              # any email and password sign in
```

| Variable | |
| --- | --- |
| `SOM_PROFILE_DIR` | Keeps everything som saves in this folder, and runs beside an open som |
| `SOM_UPDATE_URL` | Another update manifest (plain `http` only for `localhost`). Copies that weren't installed only look for updates when it is set |
| `SOM_DPI` | Another scaling, such as `144` for 150%, without changing Windows' |
| `SOM_DRAW_COVERED` | Draws even when other windows cover it, for screenshots |

## Third-party

| Component | Version | License | Where |
| --- | --- | --- | --- |
| Dear ImGui | 1.93.1 | MIT | `third_party/imgui` |
| Inter | 4.1 | SIL Open Font License 1.1 | `third_party/inter` |

Catalog data and artwork are Apple's, shown through the iTunes Search API; songs belong to their
rights holders.
