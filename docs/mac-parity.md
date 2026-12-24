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

## Windows only

| Feature | Here | Checked by |
| --- | --- | --- |
| Automatic updates | `src/update.*` | `update` tests against a fake server |
