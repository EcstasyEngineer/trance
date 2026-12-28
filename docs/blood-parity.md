# What the Blood version would lose, and what it found

Checked on 27 December 2026 at `e7287f9`, with a look at the branches that moved during the day. **Ran** means a test
was run for this page, and the throwaway tests were deleted. Everything else was read in the code. The new player is not
built yet, so "working" means a part that works, not a player that does.

**Since this was written** (same day): the current C++ is merged in, and [since-october.md](since-october.md) says what Blood
takes from it. The language question is settled in [v4-review.md](v4-review.md). The default colours are fixed. The settings
now have the eight drones, theme changes by time, by chance or off, and a request for the next theme; the player that obeys
them is not built yet. The headset no longer needs a loader DLL. Playing sound files is **not** missing by mistake, as item 2
below says: version 4 took it out of patterns on purpose (its reference says so), and a later review listed bringing it back
as out of scope. The drone is the sound. Only the C++ playlist can still play a file.

## The biggest one: this is the wrong C++ to compare with

The Blood work started from `0822c53` (15 October). The C++ on `origin/main` is 27 commits newer, about 17,000 lines, and
released as v4.0. No Blood branch contains any of it. Making this `master` as it stands would drop:

| On `origin/main` | In Blood |
|---|---|
| **The version 4 pattern language**: `parallel`, `sequence`, `cycle`, in text or JSON, with a web composer. Version 3 was removed there. | Version 3 only, with its own additions (inputs, live editing). A version 4 pattern file will not load. |
| **Theme rotation on a clock**: every 20 s of playback, or by chance at each section, or off, and a "next" button. Font and spiral shape are drawn again with it. | Only the older rule: at the start of a pattern, once `theme_seconds` (17) have passed, three times in four. The importer names the new settings as "not known here" (ran). |
| **Eight drones** to choose from: bimbo-drone, reactor, descent, dreamy, celestial, warm, floating, sacred. | One, 312 and 60 Hz. |
| Weighted inheritance for words, clips and sounds, not only pictures | See 5 |
| Pinned words shown whole and in order, with captions repeating them | `words.say` exists; order and echo are not specified |
| Mute the drone alone, from the tray | Only mute everything, or empty the list |
| Repeatable preview without a window | None in the new design |

**Decide first:** is version 3 or version 4 the language? Everything about patterns below depends on it. Size: the drones
and the clock are small. The language is large: a second parser and a different scheduler.

## Missing by mistake

Most important first.

1. **With no settings, the spiral hides every picture.** `live.Spiral` defaults to `#C81E78` and `#000000`, both solid. The
   C++ defaults are `#FF96C832` and `#00000032`: another pink, and one fifth solid. Ran, drawing over a white picture: with
   the C++ defaults the green part averages 219 of 255, with ours 14, the same as with no picture at all. Words are also solid
   where the C++ has `#FF96C8E0`. Four values in `blood/live/live.blood`.
2. **No way to play a voice or music file.** People put a spoken session or music on the playlist, on numbered channels with
   loop, volume and fades. The playlist is cut and nothing replaced this: `Sound` has only the drone, and no `Request` plays
   a file. None of the eight patterns plays theme sounds either (ran: 0 in five rounds of each), so a sound file in a show
   folder is never heard unless someone writes a pattern with `audio`. The importer tells people "a sound plays with the
   theme whose folder it is in", which is not true. The mixer already has channels, loops and fades; the contract needs a
   place to name the file.
3. **`accelerate` has no moving pictures three rounds out of four, then nothing else for one.** It asks for every fourth cut
   to move. In version 3 each step of the ramp counts for itself. Ran: moving frames in rounds 1 to 5 were 0, 0, 0, all
   2048, 0. The count starts again whenever another pattern plays in between, so in the normal mix it hardly ever moves. The
   original, and version 4, spread it over the cuts (35 of 140). `docs/spec-grammar-v3.md` describes this as intended; it
   is a fault copied from the C++.
4. **`simple` is half of what it was.** The original drew two pictures at once: the main theme's, and half a turn later the
   other theme's over it at half strength. It was cut to one picture in December 2017. An audit on `origin/main`
   (`docs/exploration/v4/PARALLEL-IDENTITY-AUDIT.md`) found this from the owner's memory of it, and version 4 put it back
   under the name `parallel`. Blood has the single picture.
5. **Weighted inheritance cannot be done fully from what the folder code hands over.** Each file says which folder it came
   from, so pictures, clips and sounds can be weighted. Three gaps:
   - Words are one flat list with no source, so a small folder's words drown in a large parent's.
   - `only` on a child sets its parent's weight to 0 (ran: parent 5 became 0). The C++ keeps the parent's own weight for
     the mix, so playing one theme alone changes its mix here.
   - The rebuilt bank (`blood/bank2`) deals from one flat deck in the parts written so far; the part that would choose the
     source is not there yet. The old Blood bank does weight pictures, and its tests pass (ran, 29 of 29).
6. **Nothing asks for "next".** No `Request` brings in the next theme or pattern. Someone running a session from `tist` will
   want that before most settings. The C++ now has it.
7. **`zoom` lost its partner.** `draw_depth` in `system.json` sets how strong the approach is, on the desktop too. It is in
   neither the contract nor the importer, so anyone who changed it gets a different look. Eye spacing is missing too, and
   the headset needs it.
8. **Linux** builds in the C++, as experimental. Blood is Windows only, and the design does not say so.
9. **The guide for agents gives wrong advice.** `blood/ctl/guide.blood` says never to cut faster than 21 ticks and that the
   player holds cuts back. Both were dropped today, and three of the eight patterns break that rule on purpose.
10. **TGA, PSD, HDR, PPM, PGM and QOI** are taken for pictures by `blood/show/kinds.blood` (ran for TGA: listed, no note),
   but the new decoders in `blood/media` read none of them. The C++ reads all but QOI. Either report them as unreadable or
   read them. AIFF sound is also gone; that one is reported.
11. **Phrases with `|`** are being split into wordings in `blood/bank2`. Only the spacing of repeats was agreed. This is a
    feature nobody asked for, and it changes text that contains `|`.

## Kept and working

| What | State |
|---|---|
| The drone: split between the ears and pulsed in opposite phase, level by loudness with a peak limit, 0.3 s glide between settings | Same sums as the C++, checked against the direct formula (ran, 11 of 11). Not listened to. |
| `beats` and `locked` | Kept in the language. The player must work out the beat from the loudest pulsed tone and reopen the pattern when tone or `fps` changes. As in the C++, this matches the rate, not the exact moment of the beat. |
| Theme sounds from a pattern (`audio`, `loop`, `volume`, `stop`) | Kept, unused by the eight |
| The eight patterns of version 3 | Same draw calls as before inputs were added; including fault 3 |
| Themes from folders, two on screen, a third loading | Folder code works (ran, 22 of 22); the bank is being rebuilt |
| Overlay, Shift+F11, tray | Written in `blood/stage`, tested on hidden windows only. The new design hardly mentions them. See below. |
| Words: capitals, broken in two near the middle | Kept, and better: accents, UTF-16 and other alphabets work |
| Never black: the last good picture stays | Old bank yes; must be carried into the new one |

## Kept but changed

| What | How it differs | Is that right? |
|---|---|---|
| Text look | At `e7287f9` titles have edges and wrapping, and captions are six times as strong in another colour. The flash guard is also still in and on. `blood/senses` removes all of it. | Merge `blood/senses` before anyone judges the look |
| Leaving out files | By name or `*.gif`, instead of full paths. A child's list now also hides files it inherits. | Yes |
| Pins | One saved pin used to keep a theme on screen beside others; `only` plays it alone. Pinning two or more is the same. | A small loss. The importer says so. |
| Freezing the list of themes | New folders always join, unless `only` is used | Yes |
| Hide everything | `screen: hidden` replaces full, window or overlay. The key must remember which to go back to, and hiding must still clear the overlay and leave pause and mute as they were asked. | Write it down; the old rules are in `blood/stage/desk.blood` |
| Pattern stays on | A round of 2048 ticks is kept about half the time. The rule lives only in the old `blood/app/director.blood`. | Carry it over, or the mix changes |
| Mistakes in expressions | Refused, where they used to count as 0 | Yes, but an old pattern may stop loading |
| F1 diagnostics | Nothing in the new design counts loaded or failed pictures. `Now` has the names of themes and notes only. | Notes cover broken files; loading is invisible |

## Cut on purpose: still right?

| Cut | What people used it for | Covered? |
|---|---|---|
| Playlists | "Two minutes of calm, then the main part, then end", and branches by chance | **Only for someone who scripts.** `tist` runs a list of commands and can glide a number over seconds, but has no `wait`, so even two timed steps need a real script and a second program left running. One `wait 2m` in `tist` would cover most of it. Sub-lists and branches: fine to cut. |
| Several programs | Moods within one session | Mostly. `night.json` beside `show.json` works, and `Open` changes to it. Not checked: whether that keeps the loaded pictures or reloads them. |
| Variables | Choosing a version at the start | Yes: several settings files. The C++ never applied its own defaults, so few can have relied on it. |
| Playlist sounds | Voice and music | **No.** See 2 |
| Archives, 30 tools, the old line protocol | Sharing; other programs | Yes |
| Video export | Making a file to share. The C++ lost it long ago; only its settings remain (size, rate, length, quality, 3D). | Coming back as `trance-render`, with sound. Not written yet. 3D is not planned. |

## Headset

It was parked and is back in the design as of `blood/headset`. Our side exists in `blood/xr` and passes its tests against
a pretend runtime (ran, 20 of 20). It has never been tried on a headset, nor has the C++.

To bring it back:

- **The loader.** `blood/xr` looks for `openxr_loader.dll` beside the program, which nobody ships, so today it can never
  attach. The C++ links the loader in: `openxr_loader.lib` from the same vcpkg folder. Do that, or read the active runtime
  from the registry and open it directly, as the design now says.
- Eye spacing and draw depth in the settings, large enough text when a headset attaches late, and pacing handed to the
  headset while it runs.
- A person with a headset: the list is in `docs/spec-xr-unified.md`, T1 to T13.

## What the original patterns did that these do not

The original drawing code is not in this repository: `docs/intent-screenplays.md` points at commit `ae7d94c`, which went
when the history was rewritten. The audit named above read it from an old copy kept on this computer. I did not go looking
in other folders for it, so this table rests on that page, that audit and the comments in `builtin_patterns_v3.cpp`. The
old copy is the thing to compare against if "as it was" means the original and not version 3.

| Pattern | For | Known differences from the original |
|---|---|---|
| `accelerate` | One long build into a sustained strobe | Moving cuts, see 3; it used to pick every 2nd, 4th, 8th or 16th each time. Faster and theme-changing on purpose. |
| `slow_flash` | Slow against fast | No call and answer between caption and word; fast words do not blink |
| `sub_text` | A wall of words | No phrase spelled out in front; themes by lot, not in turn; the refill does not slow from pass to pass |
| `flash_text` | Melting | Words stay on through the whole dissolve; no moving dissolve |
| `simple` | A resting base | One picture where there were two, see 4; no whole phrase |
| `super_parallel` | A stack of three | No solos |
| `animation` | The moving picture is the subject | Close: the still fades over 8 ticks, not 16, to keep the empty half |
| `super_fast` | A held picture out of a blur | No glimpse of the next cut; no change of theme after a hold |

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
| 11 | Changing the speed of a warp makes the picture lurch, more the longer it has played. Add up time times speed. Not fixed in Blood either. | `src/trance/director.cpp` | Small |
| 12 | A picture returns only after 16 others of its theme; now the last 8 are only made less likely | `src/trance/theme_bank.cpp` | Small |
| 13 | Say which files were left out and why, instead of taking everything unknown for a picture | `src/common/session.cpp` | Small |
| 14 | Changes on disk take effect while it plays, with the last good version kept | `src/common/session.cpp`, `src/trance/theme_bank.cpp` | Large |
| 15 | Patterns with inputs that can be turned while they play, and edited without a restart | `src/trance/visual/` | Large; in version 4 it is a new design |
| 16 | **Looking for a headset can start SteamVR** when it is the active runtime, even with no headset connected. Ask only while it is already running. (From SteamVR's own log of an earlier run; the 5 second retry was read in the code.) | `src/trance/render/openxr.cpp` | Small |
