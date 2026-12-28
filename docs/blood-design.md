# The Blood version: design

This is a refactor around what Blood does well, not a port. The C++ is a source of ideas and tested numbers, not a
feature list. The purpose is patterned images, words, motion and a drone that hold attention without wearing out. What
serves that stays; the rest has to justify itself.

Status: being built. `blood/live/live.blood` is the contract; this page explains it.

## A show is a folder

```powershell
trance C:\path\to\show
```

Without a folder it plays the one it was started in, which for a double-click on `trance.exe` is the one it lies in.

- Every subfolder is a theme, named by its path. Files are sorted by what they are: pictures, clips, fonts, and words
  from `.txt` files. Every `.pattern` file is a pattern. Trance plays no sound files; a folder that holds some gets one
  note saying so.
- `show.json` is optional and names only what differs from the defaults. With no file, everything found plays.
- Everything on disk is live. Adding, changing or removing a file takes effect while it plays. A file that is broken
  halfway through an edit keeps the last good version playing and leaves a note saying what is wrong and where.
- Anything can be turned off: a theme (`on`), a pattern (`on`), one file or a kind of file (`skip`). `only` is the
  opposite: play just these. New files join by themselves unless something says otherwise.

There is no database, cache file or registry entry.

## One description, three uses

`Show` is one Blood struct with `@derive(std.Json, std.JsonSchema)`. That gives the file format, the messages on the
wire and the schema an agent reads, so they cannot disagree. Unknown names are refused by name, with line and column.

Changes made while it runs form a layer over the file: JSON merge patch, where `null` uncovers the file's value again.
`save` writes the layer into the file; `reset` drops it. Nothing is written unless asked.

## Three programs

| Program | What it is |
|---|---|
| `trance.exe` | Plays a show. The menus (F2) are part of it. |
| `tist.exe` | The remote control: the same menus for someone running the session from another computer, like a DJ. The same program works from a command line (`tist fps 90`, `tist themes.coast.on false`) and serves an agent (`tist mcp`: `look`, `change`, `see`). |
| `trance-render.exe` | Turns a show into an MP4, with the drone: `trance-render FOLDER film.mp4 5m`. The same show and seed give the same film, however fast the computer is. |

The menus are one package that talks in typed questions and answers and never waits for either. In `trance.exe` they are
handed straight to the player; nothing goes over a network to change a setting on the same machine. In `tist.exe` the same
questions travel to a player, on this computer or another.

- **On the same computer** `tist` uses a named pipe that only the same Windows user can open. Always there.
- **Over a network** it is off until someone ticks "Allow remote control" in the tray menu or the menus. That choice, and
  the pairing code a remote must give, belong to the computer, not to a show: they are kept beside the player's own
  settings, and neither a show's file nor a remote can change them. A remote can steer the show and see it. It cannot
  open other folders, name files to write, or quit the player.

## Patterns can be steered

A pattern declares named inputs and reads them in expressions. The console, an agent or a script changes an input and the
running pattern follows, gliding instead of jumping. Editing a pattern file swaps it in without a restart.

## What must not change

- **The patterns look and move as they were designed.** Flashing is part of that. Nothing in the player holds back,
  repeats or softens a frame. A separate test program can report how a pattern measures against ITU-R BT.1702 and
  WCAG 2.3.1; it changes nothing.
- **No lost frames.** Loading, decoding, uploading, menus and remotes never make a frame late while the computer has
  capacity to spare.
- **The hierarchy of themes.** A theme can inherit from its parent folder, on up. An inherited pool is drawn by each
  source's weight, not by how many files it has, so a small folder is not swamped by a large parent.
- **Little memory.** Two themes ready and a third loading, a bounded set of each held at a time, however large the
  library. It has to be comfortable on a computer with 2 GB.
- **The drone, the only sound.** There are no sound files and no sound effects. Each tone is both split between the ears
  and pulsed, so it works on headphones and on speakers. The default is 312 Hz and 60 Hz at -28 dB, as before. It fades
  in and out and never clicks.

## Cut, and why

| Cut | Instead |
|---|---|
| Playlists, sub-playlists, variables, conditions | A script or an agent steering the show, which can do all of that and react as well |
| Sound files: music, voices and effects from themes, patterns and playlists | The drone |
| Several programs in one session | Several shows: a folder can hold `night.json` beside `show.json` |
| 30 MCP tools, the old line protocol, most options | Above |
| Export to zip, `.trance` archives | A show is already a folder |
| Legacy `.session` and `.cfg` import | The C++ version converts them to JSON; `tist import` turns that JSON into a show |
| libvpx | A WebM decoder in Blood, checked frame by frame against libvpx |

## Headset

OpenXR output is part of the player. Our side is Blood; the headset maker's runtime is the only thing it links to, found
the way the OpenXR loader finds it, so nothing extra has to be shipped. Without a headset it says nothing at all. Its
state is one calm line in the menus, never a warning, unless a headset that was working stops.

## Size

No DLLs beyond Windows itself, and as small as is sensible. The first complete build was 6.4 MB. The player without
menus should land near 1.2 MB; the menus add to that, and are worth it. The first `trance.exe` with
everything in it is 3.1 MB, or 2.9 MB built with `--lto full`.
