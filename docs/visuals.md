# Visuals

Built-ins and custom visuals use the same pattern compiler. Custom visuals accept
pattern text or JSON through the same source loader. A program supplies themes,
speed, colors and entrainment. See the [pattern grammar](spec-grammar-v4.md),
[native runtime](engine-today.md), and
[composer](exploration/authoring/README.md).

## Built-ins

| CLI name | JSON type | Behavior |
|---|---|---|
| `accelerate` | `accelerate` | Increasing image cadence through a cadence ramp. |
| `slow_flash` | `slow_flash` | Slow and fast flashing phases. |
| `sub_text` | `sub_text` | Image with scrolling subtext. |
| `flash_text` | `flash_text` | Image crossfade with text. |
| `parallel` | `parallel` | Two staggered primary/secondary image lanes. |
| `super_parallel` | `super_parallel` | Three staggered image layers. |
| `animation` | `animation` | Animation and a crossfading image layer. |
| `super_fast` | `super_fast` | Rapid base cuts, bounded bursts, randomized word/animation accents. |

Sources: [builtin_patterns_v4.cpp](../src/trance/visual/builtin_patterns_v4.cpp).
These express current intended effects; their frame sequences are not a
compatibility contract with retired hand-coded visuals.

## Selection and errors

The director combines enabled built-in and custom-pattern weights in one pool.
Saved visual pins restrict the pool. A visual can remain selected for more than
one cycle.

`--visual=NAME` plays that built-in for the run. `--pattern=FILE` plays that
pattern file. The flags are mutually exclusive. Runtime `visual` also accepts
active-program custom names. `unload pattern` returns to the program's own schedule.

## Themes

Theme rotation is not a pattern effect. The engine advances the theme queue in
one of three modes, chosen per program:

- Timed (the default) advances every `theme_rotation_seconds` of active playback
  (default 20), including in the middle of a long visual, including one held
  with `--visual` or `--pattern`.
- Chance rolls `theme_rotation_chance` percent (default 25) each time a pattern
  moves to its next section, and each time a pattern finishes and the next one
  starts. A section change is a sequential or random composition starting another
  of its subpatterns. Anything under a cadence is a beat within a section and
  does not roll. Slow Flash and Super Fast have sections of their own; the other
  built-ins roll once, when they end.
- Off never advances on its own.

The F2 next button and the `advance` command ask for one step in every mode,
including off. A successful advance then attempts to
re-roll the font and the spiral shape. The font and the subfont each attempt a
new pick on one roll in four, and an empty font is always replaced. The spiral
attempts a new shape on three rolls in four. An attempt can select the value
already in use, and a pool of one font has no other identity to land on. Spiral
*spin* is separate and still comes from the pattern.

An image lane that flips between primary and alternate (`accelerate`, `alternate`)
only switches the two themes already on screen. It does not pull a new theme
from the pool. A saved solo stays resident and a positive-weight theme fills the
other slot, unless nothing else can be drawn, in which case both slots may show
the solo. A runtime pin of one theme occupies both slots. Two distinct pins are
that pair, in either order. Three or more are a lottery of two different members.
Unpinned picks do not repeat the queue tail while another theme has weight.
The percent beside a theme weight is the configured share, not the pick odds:
two enabled themes alternate even at 99 and 1.

Built-in parse failures are fatal. A session custom pattern with invalid syntax
is skipped with a warning; other visuals remain eligible. A missing referenced
file fails the session load. A pattern file or `--pattern` source that does not
parse reports a diagnostic rather than silently choosing another visual.

## Nested timing

A pattern has three composition kinds: parallel, sequential and random. One occurrence
scheduler handles their timing, cadence/ramp, phase offsets, explicit repetition,
and subpattern looping. A finished finite child remains inactive unless its owner
loops it. Inherit calculates a pattern's length from its finite timed subpatterns
at any nesting level. Omitted durations still use the enclosing window. Random patterns expose random or round-robin order,
self-selection, cooldown and probability checks on child edges.

Local motion clocks are distinct from total elapsed program duration. Structured
curves can read local, scene or named ancestor progress.

## Pipeline and diagnostics

```text
Pattern text or JSON → compiler → occurrence scheduler + output state
            → per-frame rendering
```

Scheduled selections update output state; rendering reads that state and
occurrence clocks for opacity, zoom, and motion. Each image owns its capture.
Text and theme audio have fewer independent content slots.

F1 shows the cycler tree and active phase labels. Theme stars identify visible
image layers drawn from live slots that frame. Still-cache counts and animation
counts are separate.

`trance --lint [session]` parses, lowers, compiles, and evaluates expressions
without a window. It is author feedback, not proof of every runtime schedule.
`v4_runtime_test` and `v4_native_execution_test` check scheduling, image ownership
and animation behavior across frame advances.

Implementation: [director.cpp](../src/trance/director.cpp),
[compiled_visual.cpp](../src/trance/visual/compiled_visual.cpp),
[render_eval.cpp](../src/trance/visual/render_eval.cpp).
