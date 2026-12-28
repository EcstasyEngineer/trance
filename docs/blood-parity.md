# What the Blood version lacks, and what it does differently

First checked on 27 December 2026 at `e7287f9`, and corrected the same day for patterns, sound, themes and the tray. "Ran"
means a test was run for this page; everything else was read in the code. The player itself is not built yet, so this is about
its parts. What Blood takes from the newest C++ is in [since-october.md](since-october.md).

## Settled since the first check

| | Now |
|---|---|
| Patterns | One new language, [on one page](blood-pattern-language.md), for both the eight patterns and your own. Files in version 3 or 4 have to be rewritten. `parallel` shows two pictures at once again, and `accelerate` has moving pictures in every round. |
| Sound | The drone is the only sound, on purpose. No files are played: no music, no voices, no effects. A show with sound files gets one note about them. |
| Drones | The same eight as the C++. The default is bimbo-drone, 312 and 60 Hz at -28 dB. |
| Theme changes | By time (every 20 seconds of play), by chance, or off, and "next theme" in all three. |
| Tray | Ticks for Hidden, Paused, Overlay and Allow remote control; Menus; Quit. Opacity has a slider in the menus, and muting is there too. |
| Default colours | The same as in the C++. |
| Guide for agents | Rewritten for the new language. It sets no limit on how fast pictures may change. |

## Missing

1. **`draw_depth` and eye spacing.** `draw_depth` in `system.json` sets how strong the approach is, on the desktop too. Neither
   is in the settings or the importer; the headset needs the second.
2. **A preview without a window**, as text, that comes out the same each time.
3. **Linux** builds in the C++, as experimental. Blood is Windows only.
4. **TGA, PSD, HDR, PPM, PGM and QOI** are listed as pictures by `blood/show/kinds.blood`, but were not read by `blood/media`
   when this was checked (ran for TGA). The C++ reads all but QOI.

## Kept but changed

| What | How it differs | Is that right? |
|---|---|---|
| Leaving out files | By name or `*.gif`, instead of full paths. A child's list now also hides files it inherits. | Yes |
| Pins | One saved pin used to keep a theme on screen beside others; `only` plays it alone. Pinning two or more is the same. | A small loss. The importer says so. |
| Freezing the list of themes | New folders always join, unless `only` is used | Yes |
| Hide everything | `screen: hidden` replaces full, window or overlay. The key must remember which to go back to, and hiding must still clear the overlay and leave pause and mute as they were asked. | Write it down; the old rules are in `blood/stage/desk.blood` |
| F1 diagnostics | Nothing in the new design counts loaded or failed pictures. `Now` says whether the next theme is still loading, and notes name broken files. | Enough |

## Cut on purpose: still right?

| Cut | What people used it for | Covered? |
|---|---|---|
| Playlists | "Two minutes of calm, then the main part, then end", and branches by chance | **Only for someone who scripts.** `tist` runs a list of commands and can glide a number over seconds, but has no `wait`, so even two timed steps need a real script and a second program left running. One `wait 2m` in `tist` would cover most of it. Sub-lists and branches: fine to cut. |
| Several programs | Moods within one session | Mostly. `night.json` beside `show.json` works, and `Open` changes to it. Not checked: whether that keeps the loaded pictures or reloads them. |
| Variables | Choosing a version at the start | Yes: several settings files. The C++ never applied its own defaults, so few can have relied on it. |
| Archives, 30 tools, the old line protocol | Sharing; other programs | Yes |
| Video export | Making a file to share. The C++ lost it long ago; only its settings remain (size, rate, length, quality, 3D). | Coming back as `trance-render`, with the drone. 3D is not planned. |

## Headset

Our side is in `blood/xr` and passes its tests against a pretend runtime. It opens the headset maker's own software directly,
so no loader is shipped. The menus show one calm line about it. It has never been tried on a headset, nor has the C++; the list
of things to try is in [headset-check.md](headset-check.md). Eye spacing and draw depth still need a place in the settings.

## Worth taking back to the C++

Against `origin/main`, which already has faster text, media loading off the frame thread, GIF a frame at a time and
steady ticks. Small is under a hundred lines or so, medium a few hundred, large more.

| | What | File | Size |
|---|---|---|---|
| 1 | **A web page can command the player** while `--command_port` is on: a browser may post lines to it, among them `screenshot FILE`. Drop a connection whose first line looks like a web request. | `src/trance/net/command_channel.cpp` | Small |
| 2 | **Saving can lose a pattern.** Pattern files are overwritten in place, even when unchanged here, and a failed write is ignored. Write beside and swap, skip unchanged ones, fail loudly. | `src/common/session_json.cpp` | Small |
| 3 | A ring of playlist items with no length hangs the player. Stop after a few thousand per call. | `src/trance/playlist_runner.cpp` | Small |
| 4 | A message of the wrong shape from an MCP host probably ends the program (read, not tried) | `src/trance/net/mcp_stdio.cpp` | Small |
| 5 | Accents and other alphabets show as boxes: text is read a byte at a time. Also a mark at the start of some text files is shown as text, and capitals are made only for A to Z. | `src/trance/media/font.cpp`, `src/common/session.cpp` | Medium |
| 6 | Clicks when sound pauses, stops or is replaced. Fade over 10 ms. | `src/trance/media/audio.cpp` | Medium |
| 7 | Phone photos on their side (EXIF), and WebP pictures | `src/common/media/image.cpp` | Small; WebP needs a library |
| 8 | GIFs that ask for "restore previous" leave trails | `src/common/media/streamer.cpp` | Small |
| 9 | WebM with transparency, and the right colours for HD video, which is shown with the older standard's | `src/common/media/streamer.cpp` | Medium |
| 10 | The overlay may fail to stay on top: Windows sometimes reports success and does nothing. Leaving the topmost band first works. | `src/trance/platform/overlay_hints.cpp` | Small |
| 11 | Changing the speed of a warp makes the picture lurch, more the longer it has played. Add up time times speed. Blood has no warp any more. | `src/trance/director.cpp` | Small |
| 12 | A picture returns only after 16 others of its theme; now the last 8 are only made less likely | `src/trance/theme_bank.cpp` | Small |
| 13 | Say which files were left out and why, instead of taking everything unknown for a picture | `src/common/session.cpp` | Small |
| 14 | Changes on disk take effect while it plays, with the last good version kept | `src/common/session.cpp`, `src/trance/theme_bank.cpp` | Large |
| 15 | Patterns with inputs that can be turned while they play, and edited without a restart | `src/trance/visual/` | Large; in version 4 it is a new design |
| 16 | **Looking for a headset can start SteamVR** when it is the active runtime, even with no headset connected. Ask only while it is already running. (From SteamVR's own log of an earlier run; the 5 second retry was read in the code.) | `src/trance/render/openxr.cpp` | Small |
