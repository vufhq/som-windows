# som for Windows

A native desktop preview of [som](https://som.vufh.dev), the lightweight music app. The interface is
Dear ImGui on DirectX 11, drawn in som's own language: near-black grounds, one white ink at measured
opacities, Inter, hairline borders, the orbital cover art and the fluid "s" mark.

Playback goes through the **official YouTube IFrame player**, driven by jume's
`@vufh/youtube-player` (`MusicController` + `Queue`) inside an embedded WebView2. The player is always
visible in the Now Playing pane, never smaller than YouTube's 200 × 200 minimum. No audio is extracted,
downloaded or hidden. The four demo songs are the website's; they belong to their rights holders and
are not hosted by som.

## How it fits together

```text
ImGui UI (C++) ──JSON web messages──▶ web/player.js ──▶ @vufh/youtube-player ──▶ YouTube IFrame player
      ▲                                      │
      └──────── state, time, queue ──────────┘
```

- `src/main.cpp`: borderless Win32 window (snap, shadow, resize kept), DirectX 11, the render loop.
  The loop draws at the refresh rate only while you interact, about 30 fps while music plays,
  and otherwise sleeps.
- `src/ui.cpp`: title bar, sidebar with search, Home / Discover / Library / Liked views, Now Playing
  pane with the queue, and the transport bar.
- `src/draw.cpp`: icons, the mark, cover art, waveform and type helpers, all vector.
- `src/bridge.cpp`, `web/player.js`: the command/state protocol between the UI and the player page.
- `src/webview.cpp`: WebView2 host. The page is served from a virtual `https://som-player.example`
  origin mapped to `web/`, so the YouTube embed gets a proper origin and referrer.

Shortcuts: Space play/pause, ← → seek 5 s, Ctrl+← → previous/next, Ctrl+↑ ↓ volume, L like,
Ctrl+F search, Enter play the selected row. Media keys work too.

Likes, volume and the last song are kept in `%APPDATA%\som\settings.ini`.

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

`tools/make-icon.ps1` regenerates `resources/som.ico` from the mark.

## Third-party

| Component | Version | License | Where |
| --- | --- | --- | --- |
| Dear ImGui | 1.91.8 | MIT | `third_party/imgui` |
| Microsoft.Web.WebView2 SDK | 1.0.4191.47 | BSD-3-Clause (see `third_party/webview2/LICENSE.txt`) | `third_party/webview2` |
| Inter | 4.1 | SIL Open Font License 1.1 | `third_party/inter` |
| @vufh/youtube-player | 0.1.0 | MIT | `web/youtube-player.js`, vendored from the jume project (`packages/player/dist`) |
