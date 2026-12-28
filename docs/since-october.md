# What the C++ learned since October, and what Blood needs of it

Blood was built from `0822c53`. `origin/main` is `ff5cf60`, 27 commits newer. The pattern language is in `v4-review.md`.

**Little is lost.** Blood already does most of the speed work, often better. Four things must go in before the player is
built (1 to 4). The settings need theme changes by time, by chance or off, a "next", and the eight drones. The new theme
bank repeats two faults the C++ has since fixed (7, 8). Not everything on main is good; what to leave there is listed below.

"Ran" means tried for this page in throwaway tests; the rest was read. Branches as of bank2 `8ec995e`, tist `00ad945`,
senses `6039df4`, mp4 `58664bb`.

| | Change in the C++, and why | Blood today | Verdict, and the smallest way |
|---|---|---|---|
| 1 | **Even ticks** (`frame_pacer.h`). Ordinary jitter gave some frames too few ticks and the next too many. It looks like lag though no frame is lost. After a stall, at most a quarter second is caught up. | The old way, without that limit (`app/frames.blood`). Ran, as a simulation: 120 ticks at 60 Hz with 0.3 ms of jitter gave half of all frames 1 or 3 ticks. The new way gave each 2. | **Bring over**, about 40 lines in the player. It cannot help where ticks do not fit the screen: 144 or 90 Hz. |
| 2 | **The loading thread sends pictures to the graphics card**, through a second OpenGL context. | Better, but twice. `senses` sends slices from a task; its notes say a second context made one refresh in ten late. `bank2` slices too, and gives an address where `senses` wants the pixels. | **Not the C++ way.** Let the task in `render` copy from the bank's address, and drop one slicer. |
| 3 | **Shaders name their version.** Strict drivers refused them and drew black. | Lacks it. On such a driver the spiral would keep the player from starting. | **Bring over**: `#version 120` first, in `Gl.compile` in `stage`. |
| 4 | **A paused picture is not redrawn**, except on input, news, or ten times a second. | The old loop redraws it at full rate. | **Bring over**, in the player. A headset still gets its frames. |
| 5 | **Themes change every 20 s of playback, by chance at each section, or never.** Before: at a new pattern, after 17 s, three times in four. | The old rule: `theme_seconds` in `live`, `ask_for_themes` in `bank2`. | **Bring over, simpler**: `time`, `chance` or `off`, with 20 s and 25%. Count ticks, not the clock on the wall, so a film comes out the same. |
| | On main it lands in the middle of a picture, and all pictures jump. | Would do the same. | **A mistake in the C++ too.** Each picture stays until its own next cut. |
| 6 | **"Next"** asks for one change, in every mode, and waits until the theme is loaded. | Nothing can ask for it. | **Bring over**: `Request.Next` in `live`, a button, `tist next`. |
| 7 | **The next theme is never the one just picked**, if there is another. | `bank2` allows it. Ran, two equal themes: 40% of changes left one theme on both sides, 10% changed nothing. | **Bring over**: always leave out the last one in `Bank.pick`. |
| 8 | **Pinned words start at the first, whole, in order.** Captions repeat the one on screen. | Ran: "one, two, three, four" starts at "two", and a caption takes "four" from the titles. | **Bring over**, in `Bank.get_text`: only a title moves on. |
| 9 | **Inherited words, clips and sounds are drawn by folder weight**, like pictures. | Pictures and clips: yes. Words are one flat list, and `Bank.install` drops the folder of sounds. | **Bring over**: words with their folder in `show`, one `Source` a folder in `bank2`. Keep Blood's spacing. |
| 10 | **Eight drones.** | One, the same as main's default (ran). | **Bring over** as names and tones in `live`. Picking one replaces `bed`. The default stays 312 and 60 Hz at -28 dB. |
| 11 | **Mute the drone alone.** | Only by deleting its tones. | **Simpler**: `sound.drone`, on or off, on the Sound page. |
| 12 | **A warning for late frames.** | `senses` counts missed refreshes, in a test only. | **Simpler**: that count, in the player. The C++ also warns when nothing was lost. |
| 13 | **Started by an agent, it begins hidden and silent.** | `tist` starts it in the open, with sound. | **Bring over**: a hidden start in `wire`. |
| 14 | **Large videos decode on up to four threads.** | One thread a side, 1.5 to 2.4 times as slow as libvpx (gate 8). | **Later**, in `vp9`, if clips fall behind at 4K. |
| 15 | GIFs one frame at a time, text laid out once, a cheaper spiral, a faster scan, drone level found ten times faster, a window before the pictures. | Has them. A drone change takes 0.3 to 0.6 ms (ran). Pictures are bounded in bytes, which the C++ does not do. | **Not needed.** Keep the window first in the new player. |
| 16 | **Headset**: only its frame time, for 12. | `xr` uses it already. | **Not needed.** Neither was ever tried on a headset. |
| 17 | A preview as text, checklists, removed tests, wording. | Drawing is already a list of commands. | **Not needed.** |

**The tray.** The C++ took the check mark off Overlay and named it after the click: "Overlay off 35%" while it is on. `tist`
has the right list already (`menu/tray.blood`); `stage/tray.blood` still has to use it.

- **Keep, ticked when so:** Hidden, Paused, Overlay. New: Allow remote control. **Keep, no tick:** Menus, Quit.
- **Drop:** `+`, `++`, `-` and `--` (a slider in the menus does it), and Mute bed (the Sound page).

**Leave in the C++:** the jump (5), the second context (2), the false warning (12) and the tray wording. Also weighted theme
sounds that no pattern can play any more, weighted words that remember only the last phrase, no size limit for pictures at full
zoom, and GIFs that clear the picture one frame early (an old fault, kept).

**Out of date in `blood-parity.md`:** the spiral and word colours (fixed in `live`); the headset loader (no longer needed);
weights in the new bank (work for pictures and clips, also with `only`); "no Blood branch contains any of it" (main is merged
in, but unused). It also misses that version 4 patterns cannot play theme sounds: that gap is in both.

**Not checked:** nothing was seen on a screen or heard. The C++ was not built, and its speed figures were not repeated.
