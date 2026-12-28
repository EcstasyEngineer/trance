# Can the Blood version become the main branch?

Each line is a yes or a no, answered by running it. All of them have to be yes. Anything answered no stays no, with a
reason, until it is tried again. "The C++ version" is `main`, now v4.0, not the older `master`.

| # | Question | Now |
|---|---|---|
| 1 | Does `trance.exe` start and play from a double-click, in an ordinary folder, an empty one, and one it cannot fully read? | no: not built yet |
| 2 | Do the eight patterns look and move as they do in the C++ version, side by side? | no: only compared by draw calls |
| 3 | Does it play for an hour at 4K, with large photos and video, without losing a frame while the computer has capacity to spare? | no: not built yet |
| 4 | Does it stay within its memory limit, and run well on a computer with 2 GB? | no: not built yet |
| 5 | Does the drone sound the same on headphones and on speakers? | no: the samples match the C++, but nobody has listened |
| 6 | Do edits on disk show up while it plays, and is nothing the owner wrote ever overwritten? | no: works as a part, not yet in the player |
| 7 | Does the theme hierarchy choose as it does in the C++ version? | no: built and tested as a part, not yet compared side by side |
| 8 | Is WebM decoding at most 20 percent slower than libvpx, and still exact? | **yes**, on made-up clips and one processor core: VP8 is about 14 percent faster than libvpx, VP9 up to 16 percent slower at the median, and every frame is the same. No real film was timed |
| 9 | Does it work in a real headset? | no: finds the headset software by itself now, but never tried on one. The steps are in [headset-check.md](headset-check.md) |
| 10 | Can someone run a session from another computer with `tist.exe`, and is it off until allowed? | no: `tist.exe` works against a stand-in player on one computer, not yet with the real one or over a network |
| 11 | Does `trance-render.exe` make an MP4 that looks and sounds like the show? | no: the program works. On made-up shows all eight patterns come out, sound and pictures are equally long, and two runs show the same. Nobody has watched and heard a film beside the player, which is not built yet, and no real show was filmed |
| 12 | Does everything it needs come with it or with Windows? | no: the menus still ask for a runtime DLL |
| 13 | Does it have what `main` has: its patterns, theme changes by time, by chance or off, and the eight drones? | no: the patterns match, the player is not built. The language itself is a new version 4, and old pattern files do not load |
| 14 | Has the owner used it for a week and not gone back? | no |

Gates 2, 5, 9 and 14 need a person.
