# Runtime controls

## Window keys and F2

| Key | Action |
|---|---|
| **Escape** | Quit; in an ImGui text edit, cancel the edit instead. |
| **F2** | Toggle the control panel. |
| **F1** | Toggle visual, cycler, and theme diagnostics. |
| **M** | Toggle global audio mute. |

These keys require focus. Closing the window, F2 **Quit trance**, and Windows
tray **Quit** also exit.

If F2 opens but neither hover nor clicks respond, Alt-Tab away and back is the
known workaround for a startup focus issue.
The UI reconciles its input focus with the window to repair stale backend state.

F2 writes committed session edits to the loaded file. System/display settings go
to `system.json`; **System → Export** writes a session copy. **Windowed** takes
effect on the next launch; eye spacing applies live.

Theme media rows preview stills on hover; animation rows are labeled. Runtime
theme solos appear with a **runtime solo (not saved)** banner. F1 reports
loaded/total stills, failed image decodes, and animation counts separately:
`0/0 img 0 failed 17 anim` can be a valid animation-only theme.

F1/F2 render on the desktop with OpenXR attached, never in the headset.
See [OpenXR output](spec-xr-unified.md).

## Global hide/show: Shift+F11

On Windows and X11, Shift+F11 works while another application has focus.

- First press hides, pauses, and mutes.
- Next press restores visibility and the requested pause/mute state.
- Explicit pause/resume or mute commands while hidden change what show restores.
- Hiding clears overlay mode, making the restored window interactive.

The process stays alive. Registration failure is reported at startup.
In the hotkey-only case with no tray or usable panel, a press while already
hidden quits instead of restoring, preserving an exit route.

`--hidden` starts hidden. `--mcp` implies that same startup, whether or not `--hidden` was also passed: paused, muted, window never mapped. `show` releases it. There is no `system.json` switch for this. `--muted` separately requests mute that survives show.

## Windows tray

The menu provides Hide/Show, Overlay off with the on-screen percent or Overlay
on with `(stored N%)` once for the stored opacity, `+` `++` `-` `--` with the
percent that click would store, Paused, Mute bed / Unmute bed, Show control
panel (F2), and Quit. Mute bed silences the entrainment only. It does not
delete the layers and it does not mute other audio. **Show control panel** shows the window and
clears click-through mode so the panel can receive input. Linux has the global
hotkey but no tray.

## Overlay

`--overlay` or runtime overlay controls make the window click-through,
translucent, and always on top. Its own keys cannot reach it. Use:

- **Shift+F11:** hide, pause, and mute. Hiding also clears the overlay. Press again to restore playback. It does not quit.
- **Windows tray:** turn Overlay off, open the panel, or quit.
- **Command/MCP:** `overlay off`, `ui on`, or `hide`.

`--overlay_opacity=0.35` sets initial whole-window opacity (0–1).

## External control

`--command_port=9191` opens TCP on `127.0.0.1`. `--mcp` exposes the same
actions as stdio tools and starts hidden. See the [command reference](spec-mcp-ambient-daemon.md)
and [MCP setup](mcp-install.md).

There is no `start`/`stop` or live session-loading command. Use
`pause`/`resume`, or `hide`/`show` for visibility and silence together.

## Console progress

Playback appends a line when a pattern traversal begins, a named section changes
or restarts, or the primary/secondary theme lanes change. Section paths retain
their nesting, with local position and length in content frames:

```text
themes: primary="Landscape" secondary="Abstract"
pattern scene #1: scene 1/120f | scene/slow 1/60f
  phase scene #1: scene 61/120f | scene/fast 1/60f
```

The traversal number counts starts during this run. Up to eight active named
sections appear per line. Rapid pattern/section events are coalesced to at most
four progress lines per second, with counts of the intervening traversals and
transitions; these lines are a playback summary, not a complete event trace.
Theme changes are reported separately. A scheduled rotation also prints one line:

```text
rotation: interval=20s result=advanced
rotation: interval=20s result=waiting-on-cache
rotation: interval=20s result=empty-pool
rotation: chance=25% result=advanced
```

`advanced` is one accepted queue swap and is logged every time. The blocked
results are logged once per transition into that result, and the advance stays
due until a swap succeeds. No per-frame progress redraw is performed. A font or
spiral-shape change on that swap is a roll, not a promise.

These records go to stderr, keeping MCP's JSON on stdout. Lines append rather
than overwrite the console, preserving media errors, XR diagnostics, and useful
redirected logs. F1 supplies the continuously updated schedule view.

Implementation: [main.cpp](../src/trance/main.cpp),
[system_control.cpp](../src/trance/platform/system_control.cpp).

## Where a setting lives

F2 is the editor for the session and for `system.json`. Launch flags are the
process posture (what is forced, whether a window is up, whether a control
socket exists). Command verbs are the live remote controls. Those three are
not copies of each other. A theme weight is a session field, not a flag.

| F2 control | Persisted | Launch flag | Command |
|---|---|---|---|
| Status readout | — | — | `status` |
| Visual weight and solo | `visual_type` / `custom_visual_pattern` in the program | — | `visuals` reads. `visual` forces until `unload pattern`; it does not write the saved solo |
| Pattern source, new pattern, remove | program + pattern file sidecar | — | `load pattern` forces a file for this run |
| global fps | `global_fps` | — | — |
| Text and spiral colours | the four colour fields | — | — |
| Theme weight and solo | `enabled_theme` | — | `themes` reads. `theme pin` is a runtime overlay and is not saved |
| Inherit, auto re-scan, image exclude | session sidecar (next load) | — | — |
| Theme advance: timed / chance / off | `theme_rotation_mode` | — | — (`advance` asks for one step in any mode) |
| every (seconds, timed) | `theme_rotation_seconds` | — | — |
| per section (percent, chance) | `theme_rotation_chance` | — | — |
| Click-through overlay and opacity | runtime only | `--overlay`, `--overlay_opacity` | `overlay on` / `off` / `opacity` |
| Mute | runtime only | `--muted` (survives `show`) | `mute on` / `off` |
| Bed enable, master, layers | `entrainment` | — | `bed ...` (live; a later F2 save persists it) |
| Windowed | `system.json` (next launch) | — | — |
| Eye spacing | `system.json` (live) | — | — |
| Export | a session-file copy at a path you type. Patterns are included. The media bundle is not this button | — | — |

Launch-only, with no F2 row: `--hidden`, `--mcp` (implies hidden), `--command_port`, `--lint`, `--variables`, `--visual`, `--pattern`, `--export_archive` (a zip of the session plus its media).

Program fields with no F2 control: `zoom_intensity`, `reverse_spiral_direction`. They stay in the session file and are not given flags.

`status` adds `rotation=20s rotation_remaining_ms=20000 rotation_last=none`. `rotation_last` is `none`, `advanced`, `waiting-on-cache`, `empty-pool`, or `off`. In chance mode the first field is the percent, `rotation=25%`, and `rotation_remaining_ms` is always 0. Disabled is exactly `rotation=off rotation_remaining_ms=0 rotation_last=off`. Remaining time does not move while paused or hidden, and in timed mode it is 0 when the advance is due. stderr carries the same events; do not capture the MCP JSON-RPC stream to watch them. Under `--mcp`, logs are already on stderr and stdout is the protocol. The visual name in `status` can contain spaces, so these three fields are appended rather than parsed as a map of the whole line.
