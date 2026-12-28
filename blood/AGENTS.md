# Trance in Blood

Trance rebuilt in [Blood](https://github.com/anomalyco/blood) 0.0.25. It is a refactor, not a port: `docs/blood-design.md`
says what it should be, and `docs/blood-gates.md` what is still missing. For how the visuals should look and move, the C++ v4 in
`src` and on `archive/cpp-v4` is the reference, never the old `master`.

## Packages

One directory is one package.

| Part | Packages |
|---|---|
| Shared types and traits, no host access | `core`, `live` (settings, requests and what plays now) |
| Patterns | `lang` (the text), `sched` (clocks), `visual` (plays one), `engine` (which pattern, when themes change, what is on screen) |
| A show's folder | `show` (finds files, reads and writes settings), `themes` (the bank: chooses, decodes, keeps to a memory limit) |
| Decoding and encoding | `media`, `webm`, `vp8`, `vp9`, `mp4` |
| Drawing | `stage` (window, tray, OpenGL), `render`, `glyphs`, `xr` |
| Sound | `entrain` (makes the drone), `sound` (plays it). The drone is the only sound |
| Films | `film` (`trance-render.exe`: a show into an MP4) |
| Control | `wire` (the network door), `menu` (menus), `tist` (the remote) |
| The player | `trance` (joins all of the above: `player.blood` draws, `keeper.blood` keeps the folder, `desk.blood` answers the tray, the menus and remotes) |
| Checks | `flash` (tests a film for flashing, changes nothing), `joined` (measures bank and renderer together), `measure` (the whole player, unseen and silent) |
| Icon | `icon` (the same for every program; to change it see `icon.c`) |

## Rules

- The frame thread never waits: no files, decoding, laying out of text, menus or network there.
- No frame is held, repeated or softened, for any reason. Flashing is intended.
- `engine` owns time: when a pattern ends and when themes change. The bank only answers.
- Packages without native calls declare `caps: []`. Prefer calling the OS straight from Blood to adding C.
- Randomness and time come in as parameters or services, so that tests can repeat them.
- Tests sit beside the code in `*_tests.blood`, and none may show a window or make a sound.

## Commands

Blood 0.0.25 and Clang 16+ with `lld-link` have to be on `PATH`. From this directory:

```powershell
blood check engine
blood test engine
blood build tist.main --opt z -o tist.exe
blood build trance.main --opt z -o ../build/blood/trance.exe
blood build film.main --opt z --lto full -o trance-render.exe
```

After a change to `workspace.blood`, run `blood pkg lock`. The comment at the top of `themes/themes.blood` shows how the bank,
the renderer and the thread that sends pictures go together; `joined/main.blood` is a whole program that does it.
