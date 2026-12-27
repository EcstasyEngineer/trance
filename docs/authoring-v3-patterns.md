# Authoring visual patterns

Write one v3 pattern in a UTF-8 `.pattern` file. Comments start with `#`.
Built-ins use this same language: the Blood version keeps each in a
[file](../blood/lang/patterns) to copy and edit, and the C++ player has them in its
[source](../src/trance/visual/builtin_patterns_v3.cpp).

```text
pattern my_flash for 512f {
  every 64f { image primary zoom (curve 0 -> 0.5) }
  every 128f { word secondary }
  spiral speed 3
}
```

This selects a primary-theme image every 64 schedule frames and zooms it through
that cut. Words change every 128 frames. Both schedules run together. `primary`
and `secondary` are the two live theme sides; `runtime` chooses at effect firing.

## Keep it safe and readable

At the default 120 frames per second:

- **Full-screen cuts: 21 frames (175 ms) or longer.** Faster ones can exceed three flashes a
  second, the limit for photosensitive epilepsy. Counts scale with `global_fps`, so a program
  at 240 needs 42. A last cut that its owner cuts short counts too: make the span a multiple
  of the cadence.
- **Fast passages: under 5 seconds,** then something held for a second or more.
- **Pictures: 48 frames or more** to be understood and kept, 15 to be understood at all.
- **Words: about 24 frames each** when a phrase is spelled out in order, 60 or more alone.
- Default `caption` and `subtext` are too faint to read. Treat them as texture.

Reasons and sources: [pattern design](pattern-design.md).

## Try a pattern

```powershell
.\trance.exe --pattern=my_flash.pattern path\to\example.session.json
.\trance.exe --lint --pattern=my_flash.pattern
.\trance.exe --lint path\to\example.session.json
```

`--pattern` forces the file during playback; combined with `--lint` it checks a
standalone source without a window. That standalone lint has no beat context.
For patterns using `beats`/`locked`, reference them from the session's
`program_map.<name>.custom_visual_pattern` list and lint the session, which supplies each
program's beat period. See the [session format](session-json-format.md).
Playback requires a usable media root. F1 shows active sections, clocks, themes,
and image layers. Lint checks syntax and sampled expressions; playback checks
appearance. Neither is formal verification.

## Give each motion the right clock

`zoom 0.4` is static magnification. A `curve` moves over the nearest timed
occurrence. A named ancestor supplies a longer envelope without taking over the
child's schedule:

```text
pattern scene for 512f {
  every 32f -> cut {
    image primary zoom (curve 0 -> 0.4) alpha (curve 0 -> 1 over scene)
  }
  spiral speed (curve 1 -> 4)
}
```

Each image zooms independently while the image layer fades in and the spiral
speeds up across the scene. This is the practical reason to read a parent clock.
It works at arbitrary lexical depth: choose `over scene`, or write raw math such
as `[0.2 * scene.progress + 0.1 * this.progress]`.

Clock references are read-only. They do not merge timers, restart a parent, or
let child work run outside its owner. Prefer names to numeric ancestor depths:
adding a wrapper then leaves the intended reference readable.

A 64-frame cut displays progress 0 through 63/64. The final frame approaches a
curve's endpoint without adding a frame to show exactly 1.

## Let it be steered

In the Blood version a pattern can name what may be changed while it plays:

```text
pattern drift for 512f {
  input depth 0..1 = 0.3 glide 2s   # how far pictures come closer
  input words 0..1 = 1              # how often a word shows
  input cut 16..256 = 64            # frames each picture stays
  every [cut]f { image primary zoom (curve 0 -> depth) }
  every 32f { word secondary chance words }
  spiral speed [1 + 4 * depth]
}
```

Each input has a range, a default, and the time it takes to follow a change. Left
alone, the pattern plays at its defaults. The show's `inputs`, a console, an agent
or a script changes them by name, and one input can drive several things, as
`depth` does here.

- Use the bare name for a value, `[...]` for arithmetic: `[0.1 + depth / 2]`,
  `[depth * this.progress]`.
- Fade a picture with `alpha [NAME]`; make words come and go with `chance NAME`
  or `show [NAME > 0.5]`.
- `every [cut]f` changes from the next cut on; the one on screen finishes.
- Give `glide 0s` only to switches. Anything seen moving looks better gliding.
- Set the range to what still looks right, since nobody can leave it.

The built-ins share names, so a script works with all of them: `depth`, `words`
and `swirl` in every one; `cut` in `simple`, `sub_text`, `slow_flash` and
`super_fast`; and `calm`, how rarely it stops for a hold, in `super_fast`.

Save an edited pattern and it takes over in the middle of the cycle. See
[inputs](spec-grammar-v3.md#inputs) for what carries over, and for what cannot be
steered.

## Nest and sequence sections

```text
pattern slow_then_fast for 768f seq {
  pattern slow for 512f {
    every 64f { image primary zoom (curve 0 -> 0.5) }
    spiral speed 2
  }
  pattern fast for 256f {
    every 32f { image secondary zoom (curve 0 -> 0.5 over fast) }
    spiral speed 4
  }
}
```

`seq` runs child schedules in order; otherwise they run together. `loop N` repeats
a pattern's declared duration N times. A parent truncates unfinished children
and resets their schedules on re-entry. Image contents and hidden selection
counters persist; restarting time does not wipe visual state.

For accelerating cuts:

```text
pattern accelerate for 512f {
  every ramp 64f -> 24f steps 12 ease early {
    image runtime zoom (curve 0 -> 0.4)
  }
}
```

The 12 cuts are scaled to fill 512 frames, so the shortest here is about 30 frames, not 24.
Endpoints set relative duration shape; total duration divided by steps sets average cut
length. Each cut has its own registers and counters: inside a ramp, `anim every 4th` means
every fourth pass of the ramp, and `alternate` keeps separate state for each cut.

## Interrupt rapid cuts with a moving hold

```text
pattern cuts_and_holds for 1920f {
  burst period 24f chance 1/6 cooldown 72f duration 96f..192f {
    base {
      every 24f { image runtime zoom (curve 0.0625 -> 0.1875) }
    }
    burst { image runtime zoom (curve 0.1 -> 0.7) anim }
  }
}
```

The base cuts every 24 frames. The burst selects one animation and moves it
over its sampled 96–192-frame lifetime. An unavailable animation falls back to a
still with the same motion. Returning to a branch restarts its child schedules;
inactive branches do not select images or consume burst rolls.

The base's interruption time is unknown, so a bare base `curve` has no meaningful
percentage-complete clock and is rejected. Use a timed child or a bounded ancestor.
For repeated cuts with one long burst envelope, name the branch:

```text
pattern burst_envelope for 1024f {
  burst period 32f chance 1/4 cooldown 32f duration 64f..128f {
    base { every 32f { image primary } }
    burst -> held {
      every 32f { image secondary zoom (curve 0.1 -> 0.7 over held) }
    }
  }
}
```

Direct branch effects fire once on entry. `period` controls interruption checks;
it does not repeat those effects. Optional `enter { ... }` runs setup before
burst-body effects. Timed work belongs in `burst`, not `enter`. Fractional `env`
works in sampled bursts; frame envelopes and ramps need a fixed duration. See
the [burst reference](spec-grammar-v3.md#burst-phases).

## Crossfade with image registers

```text
pattern dissolve for 512f {
  every 64f {
    copy cur -> prev
    draw prev zoom (curve 0.4 -> 0.8)
    image secondary -> cur fade in zoom (curve 0 -> 0.4)
  }
}
```

The old image draws first; the new one fades in above it. Initially `prev` is
empty; thereafter each image continues its zoom after the copy. Registers belong
to the nearest pattern, so siblings can each use `cur`. Cadences/burst branches
share that scope. `scene.cur` can address an enclosing pattern's register.
Text does not have equivalent copyable registers.

## Show, fade, and alternate

```text
pattern accents for 512f {
  every 64f {
    image primary anim
    image secondary -> still env in 8f hold 16f out 8f
    word primary show 0f..32f
  }
}
```

The still rises, holds, falls, then stays transparent for half the cut. `fade
inout` instead spans the whole cut. `show` gates visibility without delaying
selection; use `show 0.5..1` for fractions or `show [this.frame < 8]` for raw math.
Main word/line text supports visibility windows and zoom/origin, not alpha envelopes.
`line` shows one half of a phrase at a time when the phrase came from a text file, because
the loader breaks each line in two and `line` advances by those halves.

`image alternate` flips sides each selection. `image alternate chance 0.25`
selects every time but flips only on a chance hit. Statements have independent
alternation state. Ordinary `image primary chance 0.25` instead retains the old
image on misses. Text chance also gates visibility. Chances are quantized and
clamped to 1..99 percent; omit chance for an unconditional effect.

## Audio and nominal beat lengths

```text
pattern mantra_pulse for beats 16 {
  every beats 4 { audio primary loop volume (curve 0.2 -> 0.8) }
  every beats 1 { image primary zoom (curve 0 -> 0.4) }
  spiral speed 2
}
```

`beats N` and `locked` require a pulsed entrainment layer. They use a frame period
computed when the program is parsed, not a live audio phase signal. At 60 schedule
frames/s, an 8 Hz bed becomes an 8-frame cadence (7.5 events/s), so exact sync is
not promised. A bed above about 5.7 Hz makes `every beats 1 { image … }` cut faster than
the flash limit below. Plain frame counts work without a bed.

`audio` selects from the theme's audio pool. One dedicated slot plays grammar
audio; the next selection replaces it. `loop` continues until replacement or
`audio stop`, including after the enclosing visual block ends. Volume is 0..1.
See [audio.md](audio.md) for other audio paths and volume scales.

## Reference and validation

The [language reference](spec-grammar-v3.md) lists syntax, scopes, expressions, and
limits. The [visual guide](visuals.md) maps them to code. For code changes, run
the complete build and CTest commands in [CLAUDE.md](../CLAUDE.md). Phase execution
tests exercise counter transitions that lint alone cannot observe.
