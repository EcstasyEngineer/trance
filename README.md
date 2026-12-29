# trance

trance is a visual player for self-hypnosis. It plays a folder of your own pictures, clips and words as flashing, layered
patterns with spirals, over a drone that works on headphones and on speakers. It is written in
[Blood](https://github.com/anomalyco/blood) and runs on Windows 10 and 11.

> [!WARNING]
> **Do not use this if you or anyone who can see the screen has epilepsy or is sensitive to flashing light.** It shows
> fast full-screen flashing, spirals and high-contrast changes on purpose, and nothing in it limits them.

| Program | What it does |
|---|---|
| `trance.exe` | Plays a show. **F2** opens the menus |
| `tist.exe` | Steers a running trance, from the same computer or another one. With words after it, it is a command line for people, scripts and agents |
| `trance-render.exe` | Turns a show into an MP4 |

This version is new. What has been checked, and what has not, is in [the list of gates](docs/blood-gates.md). Download
it from the [releases](https://github.com/EcstasyEngineer/trance/releases), or [build](#build) it.

## Start playing

Start `trance.exe` in a folder with pictures, or give it one: `trance.exe D:\shows\evening`.

- **Every subfolder is a theme.** Pictures, GIF and WebM clips, fonts, and words from `.txt` files are found by themselves,
  also when they are added while it plays.
- **`.pattern` files are patterns of your own**, beside the eight that come with it.
- **`show.json` holds the settings**, and only those that differ from the defaults. The menus write it when you save.

| Key | |
|---|---|
| **F2** | Menus |
| **Escape** | Hides everything, picture and sound. To quit, use the tray icon |
| **Shift+F11** | Hides it or brings it back, from any program |
| **P**, **M**, **N** | Pause, mute, next theme |

The tray icon has hiding and pausing too, the overlay (see-through, over the desktop) and remote control. More in
[controls](docs/controls.md).

## Patterns

```pattern
# Pictures drift closer, with a word on every second one.
pattern drift for 20s {
  input depth 0..0.9 = 0.4         # can be turned while it plays

  every 1s {
    image zoom 0 -> depth
    word every 2nd show 0..0.5
  }
  spiral speed 1 -> 4
}
```

See the [pattern language](docs/blood-pattern-language.md), and the [recipes](docs/blood-pattern-recipes.md) for things to copy.
A saved file plays at once, and a mistake is pointed out by line.

## Steering

```powershell
tist look
tist inputs.depth 0.8 over 10s
tist next
```

`tist help` lists everything, and `tist mcp` serves an agent over MCP. Without words it opens a window. Nothing listens on the
network until **Allow remote control** is ticked at the player; another computer then needs the pairing code shown there.

## Films

```powershell
trance-render D:\shows\evening D:\film.mp4 5m
```

## Headset

OpenXR output is built in but has never been tried on a real headset. The [steps to check it](docs/headset-check.md) are written down.

## Build

Blood 0.0.25 and Clang 16 or later with `lld-link` have to be on `PATH`.

```powershell
cd blood
blood build trance.main --opt z --lto full -o ../build/blood/trance.exe
blood build tist.main --opt z -o ../build/blood/tist.exe
blood run tist.finish.main -- ../build/blood/tist.exe
blood build film.main --opt z --lto full -o ../build/blood/trance-render.exe
```

How the code is laid out is in [blood/AGENTS.md](blood/AGENTS.md), and why in [the design](docs/blood-design.md).

## The C++ version

Up to v4.0 trance was written in C++. That version is kept on the branch
[`archive/cpp-v4`](https://github.com/EcstasyEngineer/trance/tree/archive/cpp-v4), with its own README, and its
release, [v0.4.0](https://github.com/EcstasyEngineer/trance/releases/tag/v0.4.0), stays. Its source is also still here, in `src`, for comparing the
two. `tist import OLD.json` turns one of its sessions into a show; its pattern files have to be rewritten. The
[web composer](https://ecstasyengineer.github.io/trance/) writes patterns for the C++ version only.

## License

[WTFPL](LICENSE).
