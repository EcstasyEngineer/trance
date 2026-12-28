# Can a stranger read version 4?

Two readers tried the version 4 text. The **beginner** had only the eight built-ins. The **agent** also had the
[text guide](v4-text-grammar.md) and the [reference](spec-grammar-v4.md), and wrote eight patterns. Guesses were made
first and then scored against the parser and scheduler.

| | Result |
|---|---|
| Beginner, 44 guesses about lines | 22 right, 10 half right, 12 wrong or blank |
| Beginner, 8 attempts at 3 edits | 4 loaded, 1 did what was meant |
| Agent, 8 patterns, first try | 5 loaded, and all 5 did what was meant; 3 were refused (two more tries at the phrase are not counted) |

**In short:** the shape can be read at sight; time, speeding up and the names of the two themes cannot. Most mistakes are
now refused. A control to turn while it plays, and your own words in order, cannot be said at all.

## What failed, most harmful first

1. **Numbers have no unit.** `for 10` was read as ten seconds. It is ten frames, a twelfth of a second. The slow-then-fast
   edit with whole numbers loads without a word and lasts an eighth of a second. Neither the files nor the
   guides say 120 a second. `10s` is refused with `Unknown composition clause s`.
2. **`ramp(56,12,140,early)` does not mean its numbers.** The beginner read three speeds. They are from, to and the
   number of steps, stretched to fit `for`. The real cuts go from 35 frames to 7. So the natural edits go wrong in silence:

   | To make it twice as fast | What happens |
   |---|---|
   | `ramp(28,6,140,early)` | exactly the same timing as before |
   | `ramp(28,6,70,early)` | twice as **slow** |
   | `ramp(56,12,280,early)` | right, and nobody guessed it |

3. **Nothing can be turned while it plays.** `knob pace 1 -> 4;` gives `Expected composition`. JSON has no way either.
   Version 3 had inputs, and its beginner got one working almost at once.
4. **"A word on every fourth picture" has no form.** Three natural tries, none right:
   - `parallel every 256 { word primary; }` loads, but the word stays through all four pictures.
   - `word primary chance 0.25;` loads, but is one in four by luck.
   - `word primary every 4;` is refused, although `animation 4` means just that for moving pictures.

   What works is `parallel every 256 phase 192 { word primary visible(0,0.25); }`: three sums done by hand.
5. **`primary` and `secondary` are the two themes, and nothing says so.** The beginner read "the main word" and "the second
   word". `either` was understood.
6. **`animation 4`** was read as style number four. It means every fourth picture moves.
7. **`flip 0.5`** was read as mirrored. It is the chance of changing theme. **`baseline`** and **`envelope(8,16,8)`** meant
   nothing. `triangle(0,1,0)` was read as a shape; it is a fade in and out.
8. **`zoom 0 -> 0.4`** was read as growing from nothing. 0 is normal size.
9. **`cooldown 64`** was read as a rest. It is how long no chance exit can happen.
10. **`caption` and `subtext`** were expected at the bottom. Both are faint: one small, in a random place, one in rows over the
    whole screen.
11. **No comments.** `#` and `//` are refused. Version 3 files relied on them.

## What the text refuses and an agent expects

| Written | Answer | Meant |
|---|---|---|
| `ramp(128,16,32,linear)` | `Expected early` | `early` is the only choice in text; JSON has three |
| `word "sinking";` | `Unexpected character` | words come only from the themes |
| `caption secondary`, `subtext primary` | `Unsupported output source` | JSON can |
| `sequence { image primary; ... }` | `This edge requires a composition` | each needs its own `parallel for N { }` |
| `every 8 { ... }` | `Unknown output every` | it must be `parallel every 8 { ... }` |

A spiral that breathes needed JSON, and failed there too. The reference lets any number be a triangle; the parser says
`triangle is an opacity shape only`. The reference is wrong.

## Accepted without a word

The check says `ok` to all of these:

- Two pictures in one place: the second hides the first.
- `every 2000` inside `for 1024`: one picture, never a second.
- `visible(0.05,0.1)` in an eight-frame beat: the word is chosen and never shown.
- `opacity 5`, though 1 is solid.

A sequence that is too long or too short for its owner **is** warned about.

## What worked at sight

`every 64 { }`, `sequence`, `repeat 2`, `chance 0.5`, `spiral speed 1 -> 4`, `visible(0,0.25)`, `either`, `phase 32`, names such as
`fast_section`, and `@fast_section` once the name stands nearby. For the agent: two blended pictures, a held picture after a
blur, and slow and fast waves with `for inherit repeat 3` all worked first time. So did a phrase one word at a time: `word` steps
through a phrase by itself, though neither guide says so.

## Against version 3

Version 3's results are from its [review](grammar-review.md). It gives no score for single lines.

| Point | Better | Why |
|---|---|---|
| Agent's patterns | **4** | Version 3: 8 of 12 loaded, 2 did what was meant. Version 4: 5 of 8 and 5. |
| Mistakes played in silence | **4** | Most are refused with line and column. Version 3's beginner met at least eight. |
| Words | **4**, partly | `->` has one meaning, not five. `runtime`, `burst` and `curve` are gone; `primary` and `secondary` remain. |
| Lines that are not true | **4**, partly | Every fourth picture in `accelerate` now moves (35 of 140), and a picture and its animation share a theme. The ramp's numbers are still false. |
| Time | **3**, slightly | `64f` at least hinted at a unit; `64` hints at nothing. |
| Beginner's edits | **3**, on controls and comments | Both are gone. The word on every fourth picture failed in both. |
| Power for agents | **3** | No inputs, no arithmetic, and the text says less than the JSON. |

So few patterns are a hint, not a measurement.

## How this was checked

- **Loading:** `--lint` in an existing program built on 21 December. The version 4 parser has not changed since. `VCPKG_ROOT` is not
  set here, so nothing was built.
- **Behaviour:** `--preview_frames` is newer than that program, so it could not be run. The timing comes from a small copy of the
  scheduler, written from its source.
- **Not checked:** real pictures, a screen, or a real beginner. Both readers were one agent, which had already seen the
  project's notes with words like `primary` in them.
