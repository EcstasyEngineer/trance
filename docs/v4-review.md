# One pattern language: what to keep from version 3 and version 4

## The answer

**Write version 3's shape, with version 4's repairs and strictness, and plainer words. Call it v4.**

- Version 3 has the better language. `every 0.5s { ... }` says what happens and how often. It can be steered live.
- Version 4 has the better behaviour. It fixed real faults, needs no named picture slots, and refuses most mistakes.
- You were right about version 4's text. It is a second spelling of a file format made for the web composer. It says less
  than that format, and less than version 3.
- The new form has fewer parts than either: no arrow with five meanings, no `parallel`, no JSON form, no picture names.

Nothing here is built. The three patterns below are a proposal; no parser reads them yet. Compared: version 3 at `0822c53`,
version 4 at `ff5cf60` (still the newest `origin/main`), and Blood's version 3 with inputs.

## The new form

```text
# Pictures change faster and faster until they flicker, and the spiral speeds up with them.
pattern accelerate for 17.07s {
  input depth 0..0.9 = 0.4     # how much closer pictures are by the end
  input words 0..1 = 0.5       # how often a word shows: 0 is never, 1 is always
  input swirl 0..8 = 4         # how fast the spiral turns by the end

  every 0.296s -> 0.0633s ease early {               # from 3 pictures a second to 16
    image from either theme anim every 4th           # every 4th picture moves
      zoom 0 -> 0.1                                  # each comes a little closer; 0 is normal size
      approach 0 -> depth over accelerate            # and each starts closer than the last
    word from theme 1 show 0..0.25 chance words      # for the first quarter of its picture
  }
  spiral speed 1 -> swirl over accelerate
}
```

```text
# Pictures race past. Now and then one stays, moves and comes closer; then the race goes on.
pattern super_fast for 17.07s {
  input depth 0.1..0.9 = 0.7                  # how close the picture that stays comes
  input words 0..1 = 0.25                     # how often a word shows
  input swirl 0..8 = 3                        # how fast the spiral turns
  input picture_time 0.07s..0.53s = 0.07s     # how long each racing picture stays
  input rarity 0..64 = 12                     # one chance in this many that a picture stays; 0 is never

  usually {
    every picture_time { image from either theme zoom 0.0625 -> 0.1875 }
  }
  sometimes chance 1/rarity every 0.07s for 0.8s apart 0.53s {
    image from either theme anim zoom 0.1 -> depth
  }
  every 0.07s { word from theme 1 chance words }
  spiral speed swirl
}
```

```text
# Two pictures, one see-through on top of the other, each coming closer. They take turns to change.
pattern parallel for 17.07s {
  input depth 0..0.9 = 0.5     # how close pictures come; 0 is normal size
  input words 0..1 = 1         # how often a caption shows
  input swirl 0..8 = 3         # how fast the spiral turns

  every 0.53s             { image from theme 1 zoom 0 -> depth anim every 3rd }
  every 0.53s after 0.27s { image from theme 2 zoom 0 -> depth anim every 3rd opacity 0.5 }
  every 0.27s             { caption from theme 1 chance words }     # small and faint, anywhere on screen
  spiral speed swirl
}
```

Four rules explain all of it:

1. Everything inside `{ }` runs together. Steps joined by `then` run one after another.
2. A block repeats until the block around it ends.
3. `A -> B` moves from A to B during its own block, or during the one named after `over`.
4. Later lines are drawn on top. Each `image` keeps its own picture.

## 1. Which version says it better

| | Version 3 | Version 4 text | Version 4 JSON |
|---|---|---|---|
| Lines, eight built-ins | 64 | 114, as its own formatter prints them | 712 |
| Words and signs | 462 | 501, with one more picture | |
| Deepest nesting | 4 | 4 | |
| Can be steered live | In Blood | No | No |
| An agent's patterns right at the first try | 2 of 12 | 5 of 8 | |

**Version 4 is better at** refusing mistakes, which is most of why the agent did better; one word for one job (`either`,
`opacity`); exact chances; pictures without names; and dissolves without `copy` and `draw`.

**Version 4 is worse at:**

- **Time.** No number has a unit. `for 10` loads, and lasts a twelfth of a second. `2s` is refused.
- **Speeding up.** `ramp(56,12,140,early)` cuts from 35 frames to 7. Halving or doubling both ends changes nothing at all.
- **Two languages.** JSON takes a `line`, a caption with a chance, `ease late` and subtext from theme 1. Text refuses all
  four, because no built-in happens to use them.
- **`parallel` everywhere.** It stands 34 times in the eight patterns, mostly around a single picture, to give it a clock.
  `every 8 { ... }` by itself is refused.
- **Gaps.** A part that ends early leaves nothing on screen: a 20-frame part in a 64-frame block drew 20 frames. Version 3
  repeats a shorter part, and drew all 64. So version 4 needs `loop_subpatterns` and a warning.
- **No knobs, sums or comments.** `accelerate` gets the one fixed form `sum(curve, curve)`. `#` is an error.
- **Words that mislead.** Read wrongly or not at all: `primary`, `animation 4`, `flip`, `cooldown`, `baseline`, `envelope`.

## 2. What is there only for old files or the composer

`v4;` and `"version": 4`; the JSON form and the converter back to text; `loop_subpatterns`; `inherit`; `repeat forever`;
random order, `allow_self` and `first`; `cycle` for more than two parts; `sum` of up to eight terms; semicolons.
**No built-in uses `inherit`, `loop_subpatterns`, `line`, random order or a curve with `ease`.** A new composer can read and
write the text.

## 3. What changed on screen

The old and new built-ins were played side by side, without a window, for up to 400 rounds each.

| Pattern | What version 4 does differently | Kind |
|---|---|---|
| `accelerate` | Every fourth picture moves: 502 of 2048 frames in every round. Version 3 gave 0, 0, 0, 2048, 0, 0. The cuts and the zoom are identical. (One counter per line, `Pulse` in `pattern_parser_v4.cpp`. Version 3 copied the block 140 times, each with its own counter: `parse_ramp_cadence`.) | Repair |
| `slow_flash` | Nothing in the pictures. | - |
| `sub_text` | A picture and its movie now come from the same theme. Before, in about half of the moving frames, they did not. (One `Roll` shared by both. Version 3 tossed in `resolved_slot` for each.) | Repair |
| `flash_text` | The very first picture is there at once, not faded up from black. After that the blend is the same. | Repair |
| | When themes change, both pictures jump. Before, the old one stayed until it had melted away. (No `copy`, so `refresh_stale_registers` renews both.) | Worse |
| `simple`, now `parallel` | Two pictures, half a turn apart; the second is half see-through. Version 3 had one. | Repair, by your memory of the original |
| | Theme 1 below and theme 2 on top, where the single picture took either. Both lines have movies. | **Your taste** |
| `super_parallel` | Nothing in the pictures. | - |
| `animation` | Same theme for picture and movie, as in `sub_text`. | Repair |
| `super_fast` | Same theme for picture and movie, as in `sub_text`. | Repair |
| | A held picture always stays 96 frames (0.8 s). Before, 64 to 128. Held 39% of the time in both. | **Your taste** |
| All | Themes change on a clock, every 20 s, or by chance, or never (`theme_rotation.cpp`). Before: at the start of a round, after 17 s, three times in four (`change_themes`). | Repair |
| | The change can land in the middle of a picture, and every picture on screen jumps. Before, it came with a new round. | Worse |
| | Font and spiral shape are drawn again only when themes change. Before, at every round. | **Your taste** |

**Themes: keep the clock, drop the jump.** Changing themes needs no word in the language: all eight files would say the same
line. The show says how often. When it is time, each picture stays until its own next cut and then takes the new theme. That
is a rule for the player. How a movie should finish then has to be tried with real clips.

## 4. The model underneath

Together, one after another, one at a time: that is the right model, and **Blood's scheduler already has it.** Version 4
only made the three names visible. Its scheduler is not worth copying.

- **Inputs fit.** A length can be read as each picture starts, and the block still ends on time. Blood does this today. What
  cannot be steered is a length that others depend on: `for`, `after`, the hold, and a fade.
- **So the two-picture pattern loses a knob.** One-picture `simple` had `cut`. Two pictures that take turns need a fixed time.

| In `blood/sched` | |
|---|---|
| Reused as it is | `Phase` and `Action` (a block), `Seq` (`then`), `Off` (`after`), steering (`pace`), editing while it plays (`resume`) |
| Changed | A block can carry a list of lengths, for the speed-up. `pace` already sets a length at the same moment. `accelerate` becomes 1 block, not 140 copies, and that alone repairs its moving pictures. `Burst` holds for a fixed time. |
| Thrown away | `Rep` (`loop`), `One` (only wrapped the hidden theme request), `Par` (the parser never makes one); in the parser: picture names, the 140-fold reading, `enter`, beats |

## Every element

| Element | Decision | Why |
|---|---|---|
| `pattern NAME for LENGTH` | Keep, v3 | One line says what and how long |
| `every T { }` | Keep, v3 | Understood at sight |
| A block repeats until its owner ends | Keep, v3 | No gaps, and no word needed |
| `#` comments, no semicolons, no `v4;` | Keep, v3 | Less to type, and room to explain |
| `input NAME LOW..HIGH = X` | Keep, Blood | You asked for live steering |
| `glide` in an input | Drop | No built-in sets it; always one second |
| `[sum]` of numbers and inputs | Keep, Blood | `slow_flash` and `animation` need it |
| `.progress`, `.frame`, `.index` and the rest | Drop | `A -> B`, `over` and `approach` cover all eight |
| `over NAME` | Keep, v3 | Replaces `@scene` and `@NAME` |
| `anim`, `anim every 3rd` | Keep, v3 | `animation 4` was read as style number four |
| `every 4th` on a word too | Extend | Both beginners wanted "a word on every fourth picture". Same counter, no new word |
| `show A..B` | Keep, v3 | Clear, like `visible(0,0.25)`, and shorter |
| `spiral speed` | Keep, both | Understood at sight |
| `word`, `caption`, `subtext` | Keep, both | All three take the same options. Each needs a comment: readers expect the last two at the bottom |
| `zoom A -> B` | Keep, both | Say once in each file that 0 is normal size |
| Each `image` keeps its own picture | Keep, v4 | Ends `-> cur`, `copy` and `draw` |
| One toss for a picture and its movie | Keep, v4 | Repair |
| One counter for each line, also in a speed-up | Keep, v4 | Repair |
| Exact `chance` | Keep, v4 | 0 is never, 1 is always |
| `opacity` | Keep, v4 | `alpha` and `brightness` go |
| Mistakes are refused | Keep, v4, and extend | Also refuse a number without a unit, an `every` longer than its block, a `show` too short to see, and `opacity` above 1. All of these load in silence today |
| Themes change on the show's clock | Keep, v4 | No `new theme` line in eight files |
| Frames, `64f` or `64` | Reword: `0.53s` | Nobody knows what 64f is |
| `curve A -> B`, `-> NAME` | Reword: `A -> B` | The arrow only means from-to |
| `primary`, `secondary` | Reword: `from theme 1`, `from theme 2` | Read as "the main word" and "the second word" |
| `runtime`, `either` | Reword: `from either theme` | `either` was understood |
| `offset`, `phase` | Reword: `after T` | Says it |
| `seq`, `sequence` | Reword: `then` | Stands where you look for it |
| `every ramp ... steps N` | Reword: `every A -> B ease early` | The numbers become true: 0.296 s to 0.0633 s gives today's 140 cuts exactly |
| `burst`/`base`, `cycle`/`exit` | Reword: `usually`, `sometimes` | Only `super_fast` needs it, with two parts |
| `cooldown` | Reword: `apart T` | Read as a rest. It is the least time between two holds |
| `env`, `envelope`, `triangle`, `fade inout` | Reword: `fade in A hold B out C` | One form for all; `hold` can be left out |
| `origin`, `baseline`, `sum(...)` | Reword: `approach A -> B` | Moves the starting point and adds the zoom to it; the picture can no longer shrink by mistake |
| JSON form | Drop | One language |
| `parallel` as a word | Drop | Being together needs no word |
| `inherit`, `loop_subpatterns`, `loop`, `repeat` | Drop | `for` is always written. Steps that do not fill it evenly are refused, with their sum |
| `alternate`, `flip` | Drop | At one half it is the same as `either`; `flip` was read as mirrored |
| `chance` on an image | Drop | No built-in uses it |
| A hold of random length | Drop | A fixed one is simpler. Your taste, see below |
| `enter`, `line`, `ease late`, `ease` on a curve | Drop | No built-in uses them |
| `look`, `warp`, `drunk` | Drop | No built-in uses them |
| `beats`, `locked` | Drop | No built-in uses them, and they fail without a pulsed tone |
| `audio` in a pattern | Drop | Voice and music belong to the show, which still needs a place to name the file |

**The cut you may miss first** is `.progress`. Without it nothing can swell and sink again, as the picture in the example
`settle.pattern` does; the agent also wanted a spiral that breathes. If you want that, `zoom 0 -> 0.3 -> 0` is the smaller way.

## For you to decide

1. A hold of 0.8 s every time, or between 0.53 and 1.07 s? I chose fixed: simpler.
2. Two pictures from fixed themes, or from either? I chose fixed, as in the original.
3. Font and spiral shape: with each theme change, or each round? I chose theme change.

## What was checked

- **Ran:** a small test program made from the untouched parser, scheduler and drawing code of both commits, with a stand-in
  for the screen. It gave the frame counts above, the speed-up with other ends, and the refused lines. Theme changes were
  pretended, at one moment, in three patterns. The project's own JavaScript text test for version 4 passes. The cut lengths
  of the new speed-up were worked out separately.
- **From others:** what readers understood is from `docs/v4-readers.md` on `blood/v4-readers` and from
  [the review of version 3](grammar-review.md). So few patterns are a hint, not a measurement.
- **Only read:** the theme clock, the font and spiral rule, and Blood's parser and scheduler.
- **Not checked:** real pictures and movies, a screen, the new form in a parser, or a reader who has never seen it. The full
  C++ program was not built. No ready-made copy had the preview option.
