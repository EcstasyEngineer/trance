# Older visual ideas

Ideas from the handwritten visuals that came before the v3 patterns. They are
choices for future design, not requirements. What the present patterns do, what
each is for and what should change is in [pattern design](pattern-design.md).
The original implementation can be inspected with:

```sh
git show ae7d94c:src/trance/visual/visual.cpp
```

## Ideas not in the present patterns

| Pattern | Idea |
|---|---|
| `accelerate` | The fast end lasts long enough to feel sustained. The scene's slow approach stays distinct from each cut's motion. |
| `slow_flash` | A caption and word call-and-response in the slow section, then blinking words in the fast one. |
| `sub_text` | Alternating picture themes, a phrase spelled out in the foreground, and repeated subtext that slows from pass to pass. |
| `flash_text` | Text during only part of each dissolve, and an occasional animated dissolve. |
| `simple` | A resting rhythm with a whole phrase during the middle half of a longer cycle. The [proposed version](patterns/simple.pattern) does this. |
| `super_parallel` | Layered passages with short solos in which one picture is fully visible. |
| `super_fast` | A preview of the next cut, and a change of theme after each hold. |

## The useful distinction: selection, movement, visibility

A held image can still move. A frequently selected image can have no movement.
A text selection can change while its draw is hidden. Treat these as three
independent decisions:

- **Selection:** when an effect fetches the next item.
- **Movement:** which clock the numeric transform follows.
- **Visibility:** when the corresponding draw paints.

For a scene-wide buildup over repeated cuts, reading both clocks is useful.
The existing `over NAME` modifier and `NAME.progress` expressions provide that
without allowing children to mutate a parent's timer.

## Language support versus possible future work

The public language already has `show` visibility windows, `env` envelopes,
`line` for phrase selection, `alternate` for statement-local theme alternation,
image `copy`, nested schedules, and named ancestor-clock reads. Prefer composing
these features before adding another keyword.

The current parser has no general text-register system, `spell` type-out verb,
shared named alternator, or public shadow/font-cadence controls. Some underlying
runtime operations exist, but that does not make their proposed syntax shipped.
Revisit such additions only for a concrete recipe that remains awkward with the
current language.

Syntax belongs in the [language reference](spec-grammar-v3.md); runtime behavior
belongs in [engine-today.md](engine-today.md).
