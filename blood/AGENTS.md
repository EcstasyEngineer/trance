# The Blood port

A rewrite of trance in [Blood](https://github.com/anomalyco/blood) 0.0.25. The C++ under `src/` is the reference
for behaviour until this reaches parity; when they disagree, the C++ and its tests win.

- One directory is one package. `core` holds the shared types and the `Control` and `Draw` traits; `app` wires the
  rest together. Packages other than `app` depend on `core` and Blood's own packages, not on each other.
- Pure logic packages declare `caps: []`. Native calls live only in `stage`, `render`, `glyphs`, `webm`, `sound`,
  `decode`, `xr` and `app`, through `extern service`. Prefer calling the OS straight from Blood to adding C.
- Tests sit beside the code in `*_tests.blood`. Randomness and time come in as parameters or services.
- Setup: Blood 0.0.25, and Clang 16+ with `lld-link` on `PATH`.

```powershell
blood check
blood test
blood build app.main -o ../build/blood/trance.exe
```

`webm` needs libvpx copied in once; `webm/package.blood` says how.

## The app

- `run.blood` starts the tasks and `frames.blood` is the frame loop. `player.blood` holds the state and records what
  is wanted; only the loop touches the window, the sound device and files. `director.blood` picks visuals and runs
  their schedules, `host.blood` is what a visual talks to, `desk.blood` translates for the control panel.
- The frame thread must never wait: media, audio files, screenshots and the panel each have a thread, reached through
  channels, or through the byte mailbox in `booth.blood` for the panel, whose window Blood will not let a task own.
- Traits cannot use services, so drawing and theme audio are recorded as commands and carried out by the loop.
- To try it without touching the desktop: `trance --offscreen=1280x720 --muted --command_port=9191 session.json`, then
  `visual NAME` and `screenshot FILE.png` over TCP. `--frames=N --stats` prints frame times as JSON.
- Memory is mostly decoded animation: up to `animation_buffer_size` frames for each of four clips, so 32 frames of 1080p
  are 265 MB a clip. The graphics driver adds some hundred megabytes that come and go with the load on the GPU. To look
  for a leak, use a session in a folder of its own with small clips: other folders beside it join as themes.
- `taskkill` closes a visible window, or else the process's topmost hidden one. Drivers make hidden windows too, so ours
  is kept above them, and the tray and panel windows pass a close request on.
