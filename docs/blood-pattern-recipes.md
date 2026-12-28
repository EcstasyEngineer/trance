# Pattern recipes

Each of these is a whole pattern. Copy one into a file ending in `.pattern`, change it, and save: it changes while it plays.
The eight that come with trance are [here](../blood/lang/patterns). [The language](blood-pattern-language.md) is explained on
one page.

## A slow start

One picture every four seconds, hardly moving, with a word on each.

```pattern
pattern settle for 60s {
  every 4s {
    image zoom 0 -> 0.2
    word show 0.2..0.8          # not right at the change
  }
  spiral speed 1
}
```

## Deeper and deeper

Every picture starts closer than the one before. After a minute it starts again from the top.

```pattern
pattern deeper for 60s {
  every 2s { image zoom 0 -> 0.1 approach 0 -> 0.7 over deeper }
  every 4s { word show 0..0.5 }
  spiral speed 1 -> 5
}
```

## Breathing

Everything swells and sinks again, over eight seconds. Change both times to set the pace.

```pattern
pattern breathe for 64s {
  pattern breath for 8s {
    image zoom 0 -> 0.4 -> 0
    spiral speed 0.5 -> 3 -> 0.5
  }
}
```

## One picture melting into the next

The second line covers each change of the first.

```pattern
pattern melt for 40s {
  every 4s          { image zoom 0 -> 0.5 }
  every 4s after 2s { image zoom 0 -> 0.5 fade in 2s out 2s }
}
```

## Slow, then a rush

```pattern
pattern rush for 48s {
  pattern slow for 18s {
    every 1.5s { image zoom 0 -> 0.4 word every 2nd }
    spiral speed 2
  } then pattern fast for 6s {
    every 0.1s { image from theme 2 zoom 0 -> 0.8 over fast }     # one long approach through all of them
    spiral speed 6
  }
}
```

## Faster and faster

From one picture in two seconds to eight in a second. With `2s -> 0.12s -> 2s` it slows down again.

```pattern
pattern faster for 45s {
  every 2s -> 0.12s ease early { image zoom 0 -> 0.2 }
  spiral speed 1 -> 6
}
```

## A phrase, one word at a time

`word` goes through a phrase of the theme word by word. A quarter of a second each can still be read.

```pattern
pattern phrase for 30s {
  image zoom 0 -> 0.3
  every 0.25s { word from theme 1 }
}
```

## Now and then, something else

Calm pictures; about once in ten seconds a moving one comes close, never twice within five seconds.

```pattern
pattern surprise for 60s {
  usually { every 2s { image from theme 1 zoom 0 -> 0.2 } }
  sometimes chance 1/10 every 1s for 3s apart 5s { image from theme 2 anim zoom 0.2 -> 0.8 }
  spiral speed 2
}
```

## Something to turn

Give whoever directs the session three controls. Use the names `depth`, `words` and `swirl`, as the built-in patterns do,
and one script or one habit works for all.

```pattern
pattern hands_on for 30s {
  input depth 0..0.9 = 0.4                # how close pictures come
  input words 0..1 = 0.5                  # how often a word shows
  input swirl 0..8 = 2                    # how fast the spiral turns
  input picture_time 0.2s..4s = 1s        # how long each picture stays

  every picture_time { image zoom 0 -> depth }
  every 1s { word chance words }
  spiral speed swirl
}
```

## What to keep in mind

- **Flashing.** Full-screen pictures that change more than about three times a second can cause seizures in some people. Fast
  patterns need a warning, or a cut of `0.35s` or longer.
- **Pictures** need about 0.1 seconds to be understood and 0.4 to be remembered. **Words** need about 0.2 each in a phrase,
  and 0.5 alone. `caption` and `subtext` are too faint to read; use them as texture.
- **Speed.** Where `every` follows an input, set the range to what still looks right, since nobody can leave it.
