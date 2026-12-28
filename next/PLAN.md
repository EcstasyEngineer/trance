# The C++ version: work packages

Blood's program is the reference for behaviour, `next/core` holds the contracts, and `next/golden` what has to come out the same.
`core`, `sched`, `lang` and `visual` are ported and agree with Blood to the bit, except that `visual` cannot yet take over from an
edited pattern. Read `blood/AGENTS.md`, `docs/blood-design.md` and the headers in `core` before starting.

## What was measured before the work

- A player that decodes WebM, draws with OpenGL and plays through WASAPI is **569,856 bytes**: 399,764 libvpx with both decoders and no
  encoders, about 138,000 the C and C++ runtimes, the rest headers and tables. It imports only DLLs that are part of Windows.
- `lang` takes 91,000 bytes, `visual` and `sched` 18,000. At that density (20 to 90 bytes a line) the player's other 25,000 lines
  come to 0.5 to 2.2 MB; that is an estimate. So **5,000,000 bytes is no difficulty and 4,500,000 is likely; aim at 3,000,000**, near Blood's 2,959,360.
- The drone: with the runtime's `sin` and `cos`, all 11,808 samples of the eight named drones match Blood exactly.
- **libvpx does not beat Blood everywhere.** By `docs/blood-gates.md`, gate 8, on one core Blood decodes VP8 about 14 percent *faster*
  than libvpx, and VP9 up to 16 percent slower. Taking libvpx for VP8 loses that measure unless package 3 makes it up.
- libvpx 1.16.0 builds with the static runtime from what vcpkg has cached; no source had to be downloaded, though
  vcpkg looks at its index on the network when it configures for the first time.

## Rules for all

- Preset `windows-next`; build `next-release`; then `ctest -C Release` in `build/windows-next`. Without vcpkg's own checks configuring
  takes a second: `-DVCPKG_MANIFEST_INSTALL=OFF` after the first time. No new dependency.
- A part is a folder with a `CMakeLists.txt` that calls `next_part`. Say `HOT` only for work done for every frame, pixel or sample:
  that is `/O2`, everything else `/O1`. `python next/checks/size.py trance.exe` shows who uses what.
- Nobody edits another package's folder. A change to `core` is a commit of its own that says who has to follow.
- A golden check is one file, `checks/golden_NAME.cpp`. The data comes from `blood/golden` and is never edited by hand. When Blood's
  behaviour is corrected, its data is written again, and both follow.
- `/W4 /WX`, no RTTI, no `<regex>`, `<iostream>`, `<format>` or `<filesystem>` in programs: each costs from tens to hundreds of kB.
- The frame thread opens no file, waits for no lock that a worker holds while it works, and allocates nothing once things have settled.
- Tests show no window and make no sound. Remote control is tested in the process or on 127.0.0.1.

## Packages

Budgets are bytes in `trance.exe`; what is only in the other programs is marked. Together with the 570,000 above they make 3,020,000.

### 1. Engine, drone and film: `engine`, `entrain`, `sound`, `film`, and what is left of `visual` and `sched`

- Follows `blood/engine`, `entrain`, `sound`, `film`, `mp4`, and `Playing.swap` with `Tree.resume`.
- Meets: gives `core::Frame`, takes any `core::Bank`; `Bed::fill`; `film` drives the same engine by `core::FilmRate`.
- Golden: `engine.txt` (two shows of 6,000 frames with edits, play and release), `drone.txt`. If another processor takes another path
  through the runtime's `sin`, one unit in the last place is right too. Films are compared by frame and sample in order, not by a histogram.
- Budget 230,000, of which 110,000 are used. `trance-render.exe` at most 1,277,440 as Blood's.
- Faster by: evaluating constant motions once when a pattern starts; the drone with AVX2 where there is; the film's encoder fed with NV12
  made on the graphics card, instead of RGBA read back.

### 2. Folder, settings and the player: `json`, `show`, `trance`

- Follows `blood/show`, `live`, `trance`, `measure`, `icon`. `json` comes first, within a day, because 5 and 6 wait for it.
- Meets: `core/codec.h`, `core/show.h`, `core/catalog.h`; starts every thread and joins all parts. The tray answers through it.
- Golden: `settings.txt`, `schema.json` (done). The words of a settings error are part of it.
- Budget 330,000.
- Faster by: listing the folder and opening the window at once, and the first pattern's pictures before all others; watching with
  `ReadDirectoryChangesW` instead of listing again, with the listing kept for network folders.

### 3. Bank and decoders: `themes`, `media`, `webm`

- Follows `blood/themes`, `media`, `webm`. libvpx for VP8 and VP9, also for the VP8 inside lossy WebP; the lossless kind is ported.
- Meets: `core::Bank`, `core::Lender`, `core::Piece`; takes `catalog::Update`.
- Golden: `random.txt`, the records `chosen`. The pictures and sums in `blood/media/*_tests.blood` and `blood/webm/*_tests.blood` are
  taken over as tests. A JPEG by Windows' decoder may differ by 2 levels; damaged files must still give what is whole.
- Budget 400,000, besides libvpx.
- Faster by: large JPEGs decoded at a half, a quarter or an eighth (`IWICBitmapSourceTransform`); **films kept as planes and coloured in
  the shader**, which saves the conversion and 60 percent of the memory and upload; two frames of different films side by side rather than
  threads within one. Then time VP8 against Blood. If it still loses, port `blood/vp8` (2,800 lines), and only then.

### 4. Window, drawing, words and headset: `stage`, `render`, `glyphs`, `xr`

- Follows the packages of the same names. Tray, overlay, hiding and taking no focus exactly as `stage` has them.
- Meets: draws a `core::Frame` in any number of outputs; takes pictures from a `core::Lender`; gives a PNG of the screen.
- Golden: placement and layout numbers from `render/place_tests.blood` and `glyphs/glyphs_tests.blood`; pictures of all eight patterns
  against `render/reference.blood`, at most 2 levels off. Port `glyphs`: another rasterizer moves letters. For the headset port the
  search for a runtime and `xr/abi.blood`; the OpenXR loader was not tried, and is not needed.
- Budget 450,000.
- Faster by: one buffer of geometry for a frame; letters drawn and laid out on a worker, which hands over finished meshes; textures made
  ahead at the sizes that will come; the shader taking planes from package 3 without a second pass.

### 5. Menus: `menu`

- Follows `blood/menu` page by page, with `menu/shots` as the pictures to look like, and section 3 of the review
  `build/blood/astra/5-use.out.md` in the Blood worktree.
- Meets: `core::Request` and `core::Reply` and nothing else, so that it does the same in the player and in tist. Its own thread, made when
  the menus first open. Direct2D and DirectWrite, loaded only then (`/DELAYLOAD`).
- Golden: the texts and questions of `menu/menu_tests.blood` and `parts_tests.blood`, taken over as tests; shots of every page at 100 and
  200 percent beside Blood's.
- Budget 550,000. The toolkit is the largest unknown of all: start with the text editor, the slider and moving about by keyboard.
- Faster by: drawing only on a change; a list lays out the rows that are seen; no swap chain while nothing moves.

### 6. Remote control: `wire`, `tist`

- Follows the packages of the same names, also `tist mcp`, `tist import` and every command and its words.
- Meets: `core/message.h`, namespace `wire`. SHA-256, X25519 and random bytes from Windows (`bcrypt`); ChaCha20-Poly1305 is ported, because
  Windows 10 lacks it.
- Golden: `wire.txt` (what follows `bad:` need only say the same thing), and the conversation in `wire/net_tests.blood` byte by byte. Then
  each version's tist against the other's player, on this computer and over 127.0.0.1.
- Budget 200,000 (`wire` alone). `tist.exe` at most 3,252,736 as Blood's.
- Faster by: waiting for events rather than looking every few milliseconds, so an answer comes in under 1 ms and an idle player costs nothing.

Remaining for unwind data, resources and what was forgotten: 290,000.

## Order

1. `json`, a window that draws a `core::Frame` from a bank of made-up pictures, and the engine: a show can be seen on the hidden desktop.
2. Bank, words, drone, tray and remote control. From here on `trance.exe` runs with `measure`'s figures every day.
3. Menus, film, headset, `tist mcp`.

## What decides

Both versions built for release from the same day, taking turns on the same computer with the same folders, five runs each, the middle one
counting. C++ has to win or tie every line. A tie is within the spread of Blood's own five runs.

| Measure | How |
|---|---|
| Sameness | All golden checks; each tist with each player; the list of behaviour in `5-use`, one by one, tried and not read |
| Size | `trance.exe` at most 5,000,000 bytes, better 4,500,000; no DLL that Windows does not have |
| Start | Time to the window and to the first picture on the display, cold and warm, small folder and 20,000 files |
| Frames | An hour at 4K with large photos and films: frames that the display did not get in time, by `DwmGetCompositionTimingInfo` or PresentMon, not by the player's own count |
| Work in a frame | Middle, 99 and 99.9 of 100, and the longest, with text, live edits and screenshots going on |
| Decoding | JPEG, PNG, GIF, WebP, VP8 and VP9, on one core and on all; sizes on the graphics card have to be equal |
| Memory | Most in use and set aside, and on the card, at 1920x1080 and 4K, and when told of 2 GB |
| Processor and card | Share of one core and of the card while playing, paused, hidden, and with the menus open |
| Answers | `tist look`, a changed setting on screen, the menus opening, a pattern edited on disk |
| Film | Pictures a second for a minute at 1920x1080 and 4K |

People decide the rest: whether the menus feel the same, and whether the picture does.
