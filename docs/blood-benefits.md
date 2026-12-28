# What Blood gives trance

**Nobody has proved trance correct.** Lean is a tool for writing mathematical proofs about a program. Blood is not that.
It has a strict compiler that proves a few small things by itself, and good tools for testing. The honest answer is:
useful, and less than advertised.

## What you would notice

- **A damaged or hostile file cannot quietly corrupt the program.** While the VP9 video decoder was being written, broken
  test videos made it use the wrong picture size. In C++ that can overwrite memory. Here the program stopped at that line,
  and the fault was fixed. Stopping is still a crash, though: safer, not invisible.
- **Forgetting to clean up does not compile.** Open windows, video files and remote requests must be closed or answered, or
  the compiler refuses. It does not cover everything: calls straight to Windows are as risky as in C++.
- **A wrong setting is refused by name.** Until now a show could ask for the drone at +40 dB, although the limit is -6. The
  limit was written down, and the code reading the file did not check it. The limit is now part of what a loudness *is*,
  so no code can skip it.

## What you would not get

- Not speed, smoothness or the right look. Nothing here proves "no lost frames".
- Not the right behaviour. Of the 27 things the audits called wrong, about four were the kind these tools can catch, and only
  if someone had first written down the rule. Sideways photos and boxes instead of accents were not.
- Not a guarantee from the tools. Blood is an early version, and its own checker could be wrong.

## What is proved, and what is only tested

| How sure | What it means | Example in trance |
|---|---|---|
| Proved for every input | The compiler worked it out | In the VP9 decoder, 1,458 places where a number or a position could go wrong cannot. Another 349 are checked as it runs, and some code was not counted |
| Every case tried, in a small model | All orders of events, for a cut-down version | Hide, overlay, pause and open-menus, in any order: all 2,304 situations. It found one small slip that random testing had missed, now fixed. Windows itself is not in the model |
| Every case tried, small patterns | The same | Every shape of up to three parts, under any steering and saving, never skips or doubles a frame. It found a real bug: saving a pattern file while it played could stop its next picture. Now fixed. The eight real patterns are larger than this |
| Compared with something trusted | Good evidence, not proof | Video matches libvpx on 1,165 encoded frames, though 9 of 2,460 made-up broken streams differ. The eight patterns made the same drawing calls as the C++ |
| Tried on some cases | An ordinary test | "Drawing uses no new memory" is true of the frames the test ran |
| Not tested this way | | Sound, loading and drawing running at the same time. Blood can replay such timing, and we do not use it yet |

The last row is the best next step.
