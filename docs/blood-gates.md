# What the Blood version still has to show

It was the main version from 28 to 29 December 2026. Since v5.0 that is the C++ version in `next/`, which does the same, and Blood is
the second one. The answers below are about Blood. The C++ version it is compared with is on `archive/cpp-v4`.

Each line is a yes or a no, answered by running it. Anything answered no stays no, with a
reason, until it is tried again. "The C++ version" is v4.0, not the older `master`.

| # | Question | Now |
|---|---|---|
| 1 | Does `trance.exe` start and play from a double-click, in an ordinary folder, an empty one, and one it cannot fully read? | **yes**, by starting it, with its window read back from Windows: about 0.2 s to the window and 0.4 s to the first picture. An empty folder says so on screen and plays when files arrive; one with a locked subfolder and a damaged picture plays the rest and lists both. A folder that is not there gives a message that stays |
| 2 | Do the eight patterns look and move as they do in the C++ version, side by side? | no: nobody has watched both. Still pictures of all eight from both programs, with the same media, look alike |
| 3 | Does it play for an hour at 4K, with large photos and video, without losing a frame while the computer has capacity to spare? | no: an hour at 4K was played, but unseen. 86 of 219,000 frames came late, all but one of them in the three seconds in which Windows woke the monitors; none in the 15 minutes after, with somebody at the computer. On a visible screen it is untried. Five minutes at 4K, and five at 1920x1080, with 12-megapixel photos, GIFs and WebM up to 4K, lost none of 18,000 frames each, drawn unseen while nobody used the computer. With somebody at it, 219 came late in 5 minutes and 127 in 15, 15 of them because Windows held everything while the monitors woke. One cause is found and mended: programs that kept every processor busy also starved the graphics driver's thread in the player. Whether that was all has to be seen on a display that is in use |
| 4 | Does it stay within its memory limit, and run well on a computer with 2 GB? | no: never tried on such a computer. Told that it has 2 GB, it uses about 500 MB at 1920x1080 and answers and plays on one or two processors, losing some frames on one |
| 5 | Does the drone sound the same on headphones and on speakers? | no: the samples match the C++, but nobody has listened |
| 6 | Do edits on disk show up while it plays, and is nothing the owner wrote ever overwritten? | **yes**: settings, patterns and pictures were changed while it played. It keeps the last good settings while the file is broken, and refuses to save over a file that is broken or has just changed |
| 7 | Does the theme hierarchy choose as it does in the C++ version? | no: built and tested, also in the player, but not compared side by side |
| 8 | Is WebM decoding at most 20 percent slower than libvpx, and still exact? | **yes**, on made-up clips and one processor core: VP8 is about 14 percent faster than libvpx, VP9 up to 16 percent slower at the median, and every frame is the same. No real film was timed |
| 9 | Does it work in a real headset? | no: finds the headset software by itself now, but never tried on one. The steps are in [headset-check.md](headset-check.md) |
| 10 | Can someone run a session from another computer with `tist.exe`, and is it off until allowed? | no: on one computer, yes: the owner hid the player, connected with `tist.exe` and brought it back. Over its own network address pairing, settings, inputs and pictures work, quitting and opening folders are refused, and without permission nothing listens. Not yet from a second computer |
| 11 | Does `trance-render.exe` make an MP4 that looks and sounds like the show? | no: the program works. On made-up shows all eight patterns come out, sound and pictures are equally long, and two runs show the same. Nobody has watched and heard a film beside the player, and no real show was filmed |
| 12 | Does everything it needs come with it or with Windows? | **yes**: `trance.exe` asks only for what is part of Windows 10 and 11, by its import table. Not tried on a freshly installed Windows |
| 13 | Does it have what the C++ version has: its patterns, theme changes by time, by chance or off, and the eight drones? | **yes**, by running it: the eight patterns, the three ways that themes change with "next", and the eight drones by name. The language itself is a new version 4, and old pattern files do not load |
| 14 | Has the owner used it for a week and not gone back? | no |

Gates 2, 5, 9 and 14 need a person.
