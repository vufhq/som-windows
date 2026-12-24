# Parity with som for Mac

What the Mac app has, where it lives here, and how each part was checked. Ported from `vufhq/som-ios`
at commit `1acd3a1` (branch `fix/mac-full-player`).

**Status:** *done* behaves the same; *different* does the same job another way, for the reason given;
*missing* isn't there, for the reason given (or isn't there yet, while the port is under way).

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
| Cover sizes and fade | `Services/Artwork.swift` | `src/artwork.*` | different: asks for the size the screen needs at its scaling, where the Mac always asks for three times the points | |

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

## Windows only

| Feature | Here | Checked by |
| --- | --- | --- |
| Automatic updates | `src/update.*` | `update` tests against a fake server |
