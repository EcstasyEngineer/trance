# The Blood version: design

This is a refactor around what Blood does well, not a port. The C++ is a source of ideas and tested numbers, not a
feature list. The purpose is patterned images, words, motion and sound that hold attention without wearing out. What
serves that stays; the rest has to justify itself.

Status: being built. `blood/live/live.blood` is the contract; this page explains it.

## A show is a folder

```powershell
trance C:\path\to\show
```

- Every subfolder is a theme, named by its path. Files are sorted by what they are: pictures, clips, sounds, fonts, and
  words from `.txt` files. Every `.pattern` file is a pattern.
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

## One way to control it

The player listens on a named pipe that only the same Windows user can open. Each line is one JSON `Request`, each reply
one JSON `Reply`. Three small programs share it:

| Program | What it is |
|---|---|
| `trance` | The player. Window, sound, folder, pipe. No menus, no options beyond the folder. |
| `trancectl` | The console. `fps 90`, `themes.coast.on false`, `look`, `save`. `trancectl mcp` serves an agent the same thing as three tools: `look`, `change`, `see`. |
| `trance-menu` | The graphical menus, for those who want them. |

## Patterns can be steered

A pattern declares named inputs and reads them in expressions. The console, an agent or a script changes an input and the
running pattern follows, gliding instead of jumping. Editing a pattern file swaps it in without a restart.

## Cut, and why

| Cut | Instead |
|---|---|
| Playlists, sub-playlists, variables, conditions | A script or an agent steering the show, which can do all of that and react as well |
| Several programs in one session | Several shows: a folder can hold `night.json` beside `show.json` |
| 30 MCP tools, the TCP line protocol, most options | Above |
| Export to zip, `.trance` archives | A show is already a folder |
| Legacy `.session` and `.cfg` import | The C++ version converts them to JSON; `trancectl import` turns that JSON into a show |
| OpenXR | Not in this version. The code is parked in `blood/xr`, unlinked. It was never tested on a headset. |
| libvpx | A WebM decoder in Blood, checked frame by frame against libvpx |

## Size

Target: `trance.exe` at 1.2 MB or less, with no DLLs. The first complete build was 6.4 MB, mostly libvpx, the menus and the
standard library, with trance's own engine at a few hundred kilobytes.
