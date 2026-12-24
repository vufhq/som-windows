# Parity with som for Mac

What the Mac app has, where it lives here, and how each part was checked. Ported from `vufhq/som-ios`
at commit `1acd3a1` (branch `fix/mac-full-player`).

**Status:** *done* behaves the same; *different* does the same job another way, for the reason given;
*missing* isn't there, for the reason given.

## Foundations

| Feature | Swift source | Here | Status | Checked by |
| --- | --- | --- | --- | --- |
| Whole numbers kept exactly in JSON | `Foundation` | `src/json.*` | done | `json` tests, with numbers near the 64-bit limit |
| Requests, timeouts, cancellation | `Services/Net.swift` | `src/net.*`, `src/async.*` | done | `net`, `net_time`, `net_total`, `async` tests against a fake server |
| Disk cache for Apple's catalog and covers | `Services/Net.swift` | `src/http_cache.*` | done | `net` tests |
| Secrets | `Services/Keychain.swift` | `src/secrets.*` | different: DPAPI-encrypted files in `%LOCALAPPDATA%\som`, since Windows' Credential Manager limits the size of an entry | `secrets` tests |
| Redirects on account requests | `Services/Account.swift` | `src/net.cpp` | different: never followed, where the Mac follows them; Supabase sends none, and a followed one would carry the session along | `net` tests |

## Models and saved files

| Feature | Swift source | Here | Status | Checked by |
| --- | --- | --- | --- | --- |
| Songs, albums, artists | `Model/Song.swift`, `Album.swift` | `src/model.*` | done | `library`, `catalog` tests |
| Title matching, sorting, character counts | `Foundation` | `src/text.*` | done: Windows' ICU, whose data Apple's rules come from | `text` tests with accented and non-Latin titles |
| Times, dates, "Artist — Album" | `Model/Formatting.swift` | `src/format.*` | done | `format` tests |
| Genres | `Model/Genre.swift` | `src/genre.*` | done | `format` tests |
| Lyric timing and emphasis | `Model/LyricLine.swift` | `src/lyrics.*` | done | `lyrics` tests |
| Playlist model and ordering | `Model/Playlist.swift` | `src/playlist.*` | done | `playlist_order` tests |
| Server IDs and covers | `Model/ServerMusic.swift` | `src/server_music.*` | done | `format` tests |
| Liked songs and history (`library.json`) | `Services/Library.swift` | `src/library.*` | done, and more forgiving: one damaged song is skipped, where the Mac drops the file; an unreadable file is kept aside | `library` tests, including a 0.3.0 file |
| Settings | `Services/Settings.swift` | `src/settings.*` | done, in `settings.ini` | `settings` tests, including a 0.3.0 file |

## Catalog and lyrics

| Feature | Swift source | Here | Status | Checked by |
| --- | --- | --- | --- | --- |
| Search, albums, artists, charts, genre charts | `Services/Catalog.swift` | `src/catalog.*` | done | `catalog` tests with made-up answers |
| Lyrics from LRCLIB | `Services/Lyrics.swift` | `src/lyrics.*` | done | `lyrics` tests with made-up answers |
| Cover sizes and fade | `Services/Artwork.swift` | `src/artwork.*` | different: asks for the size the screen needs at its scaling, where the Mac always asks for three times the points | seen in the app at 100% and 150% |

## The music server

| Feature | Swift source | Here | Status | Checked by |
| --- | --- | --- | --- | --- |
| Home and away addresses, choosing between them, failover | `Services/MusicServer.swift` | `src/music_server.*` | done | `music_server` tests with a server in memory |
| Matching a catalog song to a server song | `Services/MusicServer.swift` | `src/music_server.*` | done | `music_server` tests |
| Plain `http://` only for private addresses | `Services/MusicServer.swift` | `src/music_server.*` | different: also refuses addresses Windows would read as public although they don't look it (`http://010.8.8.8`, `http://134744072`) | `music_server` tests |
| "Local Network access is off" | `Services/MusicServer.swift` | `src/music_server.*`, `src/net.*` | different: Windows has no such permission, so it's shown when Windows Firewall refuses the connection, in Windows' words | `music_server` tests; a real firewall rule wasn't tried |
| Testing the connection in Settings | `Services/MusicServer.swift` | `src/music_server.*` | done | `music_server` tests |
| The server's song list, albums, artists, genres, decades | `Services/ServerIndex.swift` | `src/server_index.*` | done | `server_index` tests, one with 50,000 songs |
| The list kept between launches (`server-songs.json`) | `Services/ServerIndex.swift` | `src/server_index.*` | done, in the Mac's format | `server_index` tests |
| Daily picks | `Services/ServerIndex.swift` | `src/random.h` | done: the same picks as the Mac for the same day and songs | `server_index` tests |
| Covers from the server | `Services/ServerArtwork.swift` | `src/artwork.*`, `src/picture.*` | done: in memory only | `music_server`, `picture` tests |

## Account and playlists

| Feature | Swift source | Here | Status | Checked by |
| --- | --- | --- | --- | --- |
| Signing in and out, staying signed in, refreshing quietly, errors in words | `Services/Account.swift` | `src/account.*` | done | `account` tests with made-up answers; signed in, relaunched and signed out in the app against `som_fake_server`. The real service was not contacted |
| Creating an account with an invite code | `Services/Account.swift` | `src/account.*` | done | `account` tests |
| Playlists: creating, renaming, deleting, adding, removing, reordering, offline changes sent later | `Services/Playlists.swift` | `src/playlist_store.*` | done | `playlists` tests with a pretend service |
| Each account's playlists kept apart (`accounts\<id>\playlists.json`) | `AppModel.swift` | `src/app_model.*` | done, in the Mac's format | `app` tests over HTTP to a fake service on this PC |
| The project and key the build signs in to | `Config/Supabase.xcconfig` | `config/supabase.conf` | done: the same two lines, never committed; anything but a publishable key is left out | built with and without it |
| "This build of som isn't connected to an account service." | `Services/Account.swift` | `src/account.*` | different: names `config/supabase.conf` | seen in the app |

## Recommendations

| Feature | Swift source | Here | Status | Checked by |
| --- | --- | --- | --- | --- |
| Listening log: skipped, partly heard, heard out; sessions (`listening.json`) | `Services/ListeningLog.swift` | `src/listening_log.*` | done, in the Mac's format; one damaged event is skipped, where the Mac drops the file | `listening` tests; written while skipping in the app |
| "Not interested" (`hidden.json`) | `Services/ListeningLog.swift` | `src/listening_log.*`, `src/app_model.*` | done, in the Mac's format | `listening`, `app` tests |
| Taste, ranking, spreading artists out, discovery | `Services/Recommender.swift` | `src/recommender.*` | done | `recommender` tests |
| What plays when the queue ends | `Services/Continuation.swift`, `Autoplay.swift` | `src/recommender.*`, `src/autoplay.*` | done | `recommender`, `autoplay` tests; skipped through a queue in the app until autoplay carried on |
| For you | `Services/ForYou.swift` | `src/autoplay.*` | done | `for_you` tests with pretend services |

## Playback

| Feature | Swift source | Here | Status | Checked by |
| --- | --- | --- | --- | --- |
| The queue: shuffle, repeat, Up Next, moving and removing entries | `Player/Player.swift` | `src/player.*` | done | `player` tests |
| Finding each song on the server, skipping what it doesn't have, looking the next one up early | `Player/Player.swift` | `src/player.*` | done | `player` tests |
| Carrying on at the other address, from the same moment, when one stops answering | `Player/Player.swift` | `src/player.*` | done | `player` tests with a pretend host |
| Playing a stream: the command and event protocol, the 6 s start and 10 s stall timeouts, starting partway in, one retry as a 320 kbps MP3, `library_failed` and `library_unreachable` | `Player/AudioHost.swift` | `src/audio_host.*` | done | `audio_host` tests: a real HTTP server on this PC, Windows' decoders and pretend speakers; and by playing in the app from `som_fake_server` |
| Reading a stream with the access token in headers | `Player/HeaderStreamLoader.swift` | `src/song_stream.*` | different: one path for every server, where the Mac uses it only when a token is needed | `audio` tests |
| Decoding and skipping | AVFoundation | `src/audio_track.*` | different: see below | `audio` tests, exact to a few hundredths of a second |
| Sound output, moving when the default device changes | AVFoundation | `src/audio_player.*`, `src/speakers.cpp` | done | measured the app's own sound session while playing, paused and after a skip; changing the device was only tried with pretend speakers |
| No speakers, or a Windows N edition without media features | not needed | `src/audio_host.*`, `src/player.*` | Windows only: a message says what to do | `audio_host`, `player` tests with pretend speakers; no N edition was tried |

**Why not `IMFMediaEngineEx`.** It was the suggested design. Media Foundation's own FLAC and MP3 readers,
which it uses, skip by estimating from the file's size: in a 60 second test file one landed six seconds
from where it claimed to be. It also has no separate state for a stream that has gone quiet, which som needs
to tell a server that has gone from a song that is playing. So som finds the place in the file itself, and
uses Media Foundation only to decode.

**Tests that don't apply.** `HeaderStreamLoaderTests` checks how AVFoundation's requests become HTTP ranges,
which has no counterpart here; what they protect (ranges, lengths and headers) is covered by the `audio` tests.
Every other Swift test is here under its own name or nearly (`theSmokeMovesInTheAccent…` is
`smoke.ItMovesInTheAccent…`), in the group named after what it tests.

## Look

| Feature | Swift source | Here | Status | Checked by |
| --- | --- | --- | --- | --- |
| Colours, ink steps, corner sizes, spacing, the eight accents | `Design/Theme.swift`, `Appearance.swift`, `Platform.swift` | `src/look.h` | done | read side by side; `effects` tests |
| Text | San Francisco and Inter | `src/type.*` | different: Inter throughout, at San Francisco's size, weight and line height, because San Francisco can't be shipped | `type` tests; sheets at 100%, 150% and 200% |
| Every script: Japanese, Korean, Chinese, Cyrillic, Greek, Arabic, Hebrew, Devanagari, Thai, emoji | CoreText | `src/type.*` | done. DirectWrite lays the text out, so joined scripts are joined and right-to-left text runs that way; Windows' own fonts fill in for Inter | `type` tests; sheets |
| Symbols | SF Symbols | `src/icons.cpp` | different: drawn to match, because SF Symbols can't be shipped | `type` tests; sheets |
| "som" in rounded heavy letters | `Design/FluidBackground.swift` (`SomLogotype`) | `src/type.*` | different: Inter's heaviest letters with their corners rounded | sheets |
| The smoke | `Fluid/*`, `Design/FluidBackground.swift` | `src/smoke.*`, `src/shaders/smoke.hlsl` | done | the Mac's `FluidTests`, as `smoke`; sheets |
| Genre cards: thirty palettes, the moving dots | `Design/SeersuckerShader.swift`, `SeersuckerView.swift` | `src/seersucker.*`, `src/shaders/seersucker.hlsl` | done | `seersucker` tests; sheets |
| The full player's blurred cover, blurred lyric lines, soft shadows | SwiftUI's `blur`, `shadow` | `src/backdrop.*`, `src/type.*` | done: worked out once and kept, not every frame | `type`, `effects` tests; sheets |
| Glass | `Design/Platform.swift` (`somGlass`) | `src/gpu.*`, `src/shaders/glass.hlsl` | different: a blurred, tinted pane like the Mac's older material, not Liquid Glass's bending of light | `effects` tests; sheets |

The sheets are pictures of everything above, drawn by `som_look_sheet <folder> [scale]` in the test build.

**Why DirectWrite.** Dear ImGui places one glyph per character, which breaks Arabic, Hindi and Thai. DirectWrite
comes with Windows and lays all of them out properly, so som draws each piece of text with it once and keeps the
picture. Dear ImGui itself (now 1.93.1) still draws what is typed into text fields.

## Screens

Three ways of checking are meant below. *Tests*: the `ui_*` groups of `som_ui_tests`, which click, type, drag and
scroll through the real interface without a window, against made-up answers. *Pictures*: what those tests drew,
looked at against the Swift layout. *App*: used by hand in the running app with `som_fake_server`. The `ui_screens`
group also goes through every screen at 1180×780 and 880×580, at 100% and 150%, and fails if any of som's own words
is cut short.

| Feature | Swift source | Here | Status | Checked by |
| --- | --- | --- | --- | --- |
| Sections, pages opened from them, back and forward | `SomMacApp.swift` (`MacShell`), `Views/NavigationHistory.swift` | `src/shell.*` | done | `shell` tests; app |
| The window: sidebar, toolbar, page, floating bar | `MacRootView.swift` | `src/ui/window.*` | done; the sidebar's edge can be dragged and it can be hidden, as there. Windows' own minimise, maximise and close buttons are at the right of the toolbar | tests; pictures; app, also maximised and full screen |
| Sign in, create account, "not connected" | `Views/AccountViews.swift` | `src/ui/account_views.cpp` | done; it fades from dark into the app, where the Mac cross-fades | tests; pictures; app |
| Account menu, sync status | `Views/AccountViews.swift` | `src/ui/account_views.cpp` | done | tests; pictures; app |
| Sidebar with playlists | `MacRootView.swift` | `src/ui/window.cpp` | done | tests; pictures; app |
| Home: six chips, slim bar after scrolling, every shelf | `Views/HomeView.swift` | `src/ui/home.cpp` | done | tests; pictures; app |
| Shelves that scroll sideways | SwiftUI | `src/ui/kit.*` | done: by touchpad, Shift and the wheel, or dragging | app |
| Explore, genre and decade pages | `Views/ExploreView.swift` | `src/ui/explore.cpp` | done | tests; pictures; app |
| Search, songs that aren't on the server greyed out | `Views/SearchView.swift` | `src/ui/search.cpp` | done | tests; pictures; app |
| Liked Songs, Recently Played | `Views/LibraryViews.swift`, `CollectionView.swift` | `src/ui/library_pages.cpp` | done | tests; pictures; app |
| Every album and artist on the server | `Views/ServerLibraryViews.swift` | `src/ui/library_pages.cpp` | done | tests; pictures; app |
| Album and artist pages, from the catalog and the server | `Views/AlbumView.swift`, `ArtistView.swift` | `src/ui/album_pages.cpp` | done | tests; pictures; app |
| Playlist pages: reorder, rename, delete | `Views/LibraryViews.swift`, `CollectionView.swift` | `src/ui/playlist_page.cpp`, `dialog.*` | done | tests; pictures; app |
| Song menus | `Views/SongMenu.swift` | `src/ui/parts.*`, `menu.*` | done; drawn by som rather than by the system | tests; pictures; app |
| Player bar | `MacPlayerBar.swift` | `src/ui/player_bar.cpp` | done | tests; pictures; app |
| Lyrics and Up next panel | `MacInspector.swift`, `Views/LyricsView.swift`, `QueueSheet.swift` | `src/ui/panel.cpp` | done; Autoplay is a drawn switch, and "Lyrics couldn't be loaded." has a margin the Mac leaves out | tests; pictures; app |
| Full player | `MacNowPlaying.swift` | `src/ui/full_player.cpp` | done | tests; pictures; app |
| Notices and errors | `Views/ErrorToast.swift` | `src/ui/window.cpp` | done | tests; pictures; app |
| Settings | `Views/SettingsView.swift` | `src/ui/settings_panel.cpp` | different: a panel over the page, not a window of its own. Same sections and words, plus Updates | tests; pictures; app |
| Eight accent colours | `Design/Appearance.swift` | `src/look.h`, `src/ui/settings_panel.cpp` | done | tests; app |
| Dialogs and menus | AppKit | `src/ui/dialog.*`, `menu.*` | different: drawn by som in its own colours | tests; pictures; app |
| Reduce Motion | `Fluid/*`, SwiftUI | `src/ui/kit.*` | done, from Windows' "Animation effects" | tests |
| Menu bar with every shortcut | `SomMacApp.swift` (`Commands`) | `src/ui/commands.*` | different: one menu, at the left of the title bar, since a borderless window has no menu bar. The same commands and words | `ui_keys` tests; pictures |
| Shortcuts | `SomMacApp.swift` | `src/ui/commands.*` | done, with Ctrl for ⌘ and the keys earlier Windows versions had. Two differences: opening a section, Search or Back also closes the full player, where the Mac changes the page unseen behind it; and in the full player the Lyrics and Up next shortcuts switch what is beside the cover | `ui_keys` tests; app |
| Full screen | AppKit | `src/main.cpp`, `src/ui/window.cpp` | done, on F11. It opens the full player too when there is a song, as earlier Windows versions did | `ui_keys` tests; app |
| The window comes back where it was | AppKit | `src/main.cpp`, `src/settings.*` | done, in `settings.ini`; in the middle of the screen when the one it was on is gone | `settings` tests; app: moved, maximised, off screen |
| Text size at 100%, 150% and other scalings | points | `src/ui/kit.*` | done | tests; pictures; app at 150%. Moving between monitors at different scalings wasn't tried: this PC has one |
| Screen readers | VoiceOver labels throughout | | **missing**: Dear ImGui draws pictures, and tells Narrator nothing about them. It would need a UI Automation tree of its own | |
| Typing in joined or right-to-left scripts | AppKit | `src/ui/kit.*` | different: text *fields* are still Dear ImGui's, so Arabic or Hindi being typed is shown unjoined; once it's anywhere else it is right | `type` tests |

**When it draws.** Measured on this PC at 1180×780, as a share of one processor core and of the graphics card: Home
with its smoke 5.5% and 4.1%, Explore's genre cards 2.3% and 1.3%, and nothing at all on a still page, when minimised
or when other windows cover it.

## Around the app

| Feature | Swift source | Here | Status | Checked by |
| --- | --- | --- | --- | --- |
| Noticing a move to another network | `Services/NetworkWatch.swift` | `src/network_watch.*` | done, from Windows' IP Helper | `network_watch` tests, one asking this PC's own network. Leaving a real network while playing wasn't tried |
| Coming back to the front chooses the server's address again | `SomMacApp.swift` | `src/main.cpp` (`WM_ACTIVATE`), `src/app_model.*` | done | `music_server` tests for what follows from it |
| The system's media controls: song, artist, album, cover, position; play, pause, next, previous, seeking | `Player/NowPlaying.swift`, which only the iPhone app has | `src/now_playing.*`, `src/system_controls.cpp` | done, in Windows' own. To Windows the app there is `som.exe`: an app ID of its own would split the window from shortcuts already pinned to the taskbar | `now_playing` tests; app: read back what Windows holds, including the cover, and worked every button through Windows |
| Media keys | none on the Mac | `src/main.cpp`, `src/system_controls.cpp` | Windows only. While the controls show a song the keys come from there, otherwise from `WM_APPCOMMAND`, never both | app: one press of Next moved on one song, with the window in front and minimised |

## Windows only

| Feature | Here | Checked by |
| --- | --- | --- |
| Automatic updates | `src/update.*` | `update` tests against a fake server |
| Installer | `installer/som.nsi` | `tests/installer_smoke.ps1`: an upgrade from an older version in a folder of its own, a reinstall and an uninstall, all under test names. Upgrades keep the library, preferences, secrets and song list, and remove the old player's `WebView2` folder |
| Upgrading from 0.3.0 | `src/library.*`, `src/settings.*` | `library`, `settings` tests; app: a library and volume written by 0.3.0's own code were there after starting this version |
