# The pattern language

A pattern says what is on screen, how often it changes and how it moves. It is a text file ending in `.pattern`. The words
and pictures themselves come from the show's themes. For things to copy, see the [recipes](blood-pattern-recipes.md).

```pattern
# Pictures drift closer, with a word on every second one.
pattern drift for 20s {
  input depth 0..0.9 = 0.4                 # can be turned while it plays

  every 1s {
    image zoom 0 -> depth                  # each picture comes closer; 0 is normal size
    word every 2nd show 0..0.5             # for the first half of its second
  }
  spiral speed 1 -> 4                      # faster and faster over the 20 seconds
}
```

Four rules explain all of it:

1. Everything inside `{ }` runs together. Patterns joined by `then` run one after another.
2. A block repeats until the block around it ends.
3. `A -> B` moves from A to B during its own block, or during the pattern named after `over`.
4. Later lines are drawn on top. Each `image` keeps its own picture.

## Blocks

| Write | Meaning |
|---|---|
| `pattern NAME for 10s { }` | The whole file is one pattern. A pattern inside a pattern is a part with a name; it has to go evenly into the block around it |
| `pattern a for 2s { } then pattern b for 1s { }` | First a, then b, then a again. Together they have to go evenly into the block around them |
| `every 0.5s { }` | Starts again every half second. It ends with the block around it, even in the middle |
| `every NAME { }` | The same, with the length from an input |
| `every 0.5s after 0.2s { }` | The same, but starting 0.2 seconds later |
| `every 0.5s -> 0.1s { }` | Faster and faster, or slower. The turns fill the block around them. Add `ease early` to do most of it at the start |
| `usually { } sometimes chance C every T for T { }` | The first block, until chance brings the second. Every `every`, it comes with chance `chance`, stays for `for`, and the first starts again. Add `apart T` for the least time between two of them; it is 0 if left out. Without `usually`, there is nothing in between |

Times are in seconds and need their `s`: `0.5s`, `90s`. A second is 120 frames, so the shortest time is about 0.0084 s. That
is at the show's normal `fps` of 120; at 60, everything takes twice as long.

## What is on screen

| Write | What it shows |
|---|---|
| `image` | A picture over the whole screen, chosen when its block starts |
| `word` | A large word in the middle; the next time, the next word of its phrase |
| `caption` | A small, faint phrase, anywhere |
| `subtext` | Faint rows of text over the whole screen |
| `spiral` | The spiral |

Options go behind it, in any order:

| Option | For | If left out | Meaning |
|---|---|---|---|
| `from theme 1`, `from theme 2`, `from either theme` | all but `spiral` | `from either theme` | Two themes play at a time. `either` tosses a coin each time |
| `zoom M` | `image` | `0` | How close it is: 0 is normal size. From about 0.9 it breaks up into a mosaic; the most is 1 |
| `approach M` | `image` | `0` | Added to `zoom`. For pictures that each start closer than the last |
| `opacity M` | `image` | `1` | 0 is invisible, 1 is solid |
| `fade in T hold T out T` | `image` | no fade | Fades in, stays and fades out. Without `hold` it stays as long as its block has room |
| `anim`, `anim every 3rd` | `image` | a still | The picture moves: every one, or every third |
| `every 3rd` | words | each time | Shows only every third time |
| `chance C` | words | `1` | How often it shows: 0 is never, 1 is always, `1/4` is once in four. `1/0` is never |
| `show A..B` | all but `spiral` | `0..1` | The part of its block in which it is there: `0..0.25` is the first quarter |
| `speed M` | `spiral` | `1` | How fast it turns; 4 is brisk. Below 0 it turns the other way |

`M` is a number that may move: `0.5`, `0 -> 0.5`, or `0 -> 0.5 -> 0`, which is at the middle one halfway. Add `over NAME` to
move during a pattern further out. "Words" are `word`, `caption` and `subtext`. All three take the same options.

A picture and its movie are one choice. Where a theme has no movie, the still moves in its place.

## Inputs

```pattern
pattern steered for 12s {
  input depth 0..0.5 = 0.3              # a number from 0 to 0.5 that starts at 0.3
  input picture_time 0.1s..2s = 0.5s    # a time

  every picture_time { image zoom 0 -> [depth * 1.5] }
  every 0.5s { word chance [1 - depth] }
}
```

An input is a control that the menus, a console or an agent can turn while the pattern plays. Inputs come first in the file.
A name stands wherever a number or a time could; a `[sum]` may use `+ - * / ( )`, `min(A, B)` and `max(A, B)`.

- A new value takes one second to arrive, unless the request that sets it says otherwise.
- `every`, `chance` and `sometimes` read it when they next come round. What is on screen finishes first.
- `for`, `after`, `apart`, `hold`, the times of `fade` and `sometimes`, and both ends of a speed-up are plain times, because
  others are worked out from them.

## While it plays

- **Saving the file** changes the pattern where it is. Pictures, words and everything that you did not edit go on; new lines
  begin at their next turn. A file with a mistake changes nothing.
- **Themes change on the show's clock,** not the pattern's. Each picture stays until its own next cut and then comes from the
  new theme.

## Mistakes

A mistake is refused with its line, what was found and what to type. That includes whatever could not mean what it says:
a number without its unit, more than 64 things on screen at once, an `every` longer than its block, parts that do not go evenly into theirs, a `show` that falls
between two frames, an input that can leave the allowed range, one that nothing uses, and a solid picture that hides
everything above it.

## Grammar

`#` starts a comment. Line breaks and indentation mean nothing.

```ebnf
file    = pattern ;
pattern = "pattern" NAME "for" TIME "{" { input } { item } "}" ;     (* inputs only in the outermost *)
item    = pattern { "then" pattern } | every | chance | line ;
every   = "every" ( time [ "after" TIME ] | TIME "->" TIME [ "->" TIME ] [ "ease" "early" ] ) "{" { item } "}" ;
chance  = [ "usually" "{" { item } "}" ] "sometimes" { "chance" odds | "every" TIME | "for" TIME | "apart" TIME }
          "{" { item } "}" ;
line    = "image" { from | show | ( "zoom" | "approach" | "opacity" ) move | "anim" [ "every" NTH ]
                  | "fade" "in" TIME [ "hold" TIME ] "out" TIME }
        | ( "word" | "caption" | "subtext" ) { from | show | "chance" odds | "every" NTH }
        | "spiral" [ "speed" move ] ;
from    = "from" ( "theme" ( "1" | "2" ) | "either" "theme" ) ;
show    = "show" NUMBER ".." NUMBER ;
move    = number [ "->" number [ "->" number ] [ "over" NAME ] ] ;
odds    = number | "1/" number ;
input   = "input" NAME ( NUMBER ".." NUMBER "=" NUMBER | TIME ".." TIME "=" TIME ) ;
number  = NUMBER | NAME | "[" sum "]" ;                              (* NAME of an input; time is the same with TIME *)
sum     = product { ( "+" | "-" ) product } ;
product = term { ( "*" | "/" ) term } ;
term    = [ "-" ] ( NUMBER | TIME | NAME | "(" sum ")" | ( "min" | "max" ) "(" sum "," sum ")" ) ;
```

`NUMBER` is `12` or `0.5`, with `-` in front if need be; `TIME` is a number with `s` at its end; `NTH` is `2nd`, `3rd`, `4th` and
so on. A `NAME` has letters, digits and `_`, does not begin with a digit, and is not a word of the language.
