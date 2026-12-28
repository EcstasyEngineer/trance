# The pattern language: review and proposal

Two readers tried version 3: a beginner who had only the files, and an agent who wrote twelve patterns. This page
weighs what they found and proposes changes. The eight built-ins rewritten that way are in
[grammar-proposal/](grammar-proposal/). **Nothing here is in the player.** The parser and the shipped built-ins are
unchanged; the owner decides.

## In short

- The structure of version 3 is right. The words, the units and the silence about mistakes are wrong.
- Nine changes. Most of them rename, or fold two forms into one.
- Changing themes becomes a statement, `new theme`. The pattern says **where**, the show says **how often at most**.
- The rewritten built-ins play the same. A trial parser played old and new side by side: seven of eight match to the
  last bit, `accelerate` in everything but which way its equal coin tosses fall.
- Old patterns still load. The trial parser is 218 lines longer and adds 20 KB. It costs nothing per frame.

## What version 3 gets right

Keep these:

- `every ... { }`: what happens, and how often, in one shape that nests.
- Each block has its own clock, and `over NAME` borrows an outer one. This is what lets an approach last a whole run
  while single pictures race past.
- Inputs in one line, with a range. The beginner got a knob working almost at the first try.
- `loop`, `anim every 3rd`, `fade in`, `in .. hold .. out`, `spiral speed swirl`: understood at sight.
- One parser for the built-ins and for everyone else.

## What is wrong

1. **Time is in `f`, and no pattern says what that is.** The beginner's guess was wrong by 2 to 5 times.
2. **`->` has five meanings**: from-to, name this block, store the picture here, copy to, and the ends of a curve.
3. **Everyday words mislead.** `runtime` tosses a coin. `primary` and `secondary` do not rank anything. `curve` is a
   straight line. `burst` is the slow part.
4. **Mistakes play something else, silently.** The beginner met at least eight. Of the agent's twelve patterns, eight
   were accepted at the first try and two did what was meant.
5. **Some lines are not true.**
   - `every ramp 56f -> 12f steps 140` really cuts from 35f to 7f.
   - `anim every 4th` in `accelerate` does not move every fourth picture. Each step of a ramp has its own counter, so
     three whole runs have no moving picture and in the fourth every picture moves (measured). A pattern rarely gets
     four runs in a row, so its moving pictures are hardly ever seen.
   - `image alternate chance 0.5` is described as a side that holds and then turns. At 0.5 it is a fresh, equal toss
     each time, the same as `runtime`.
   - The warning about black around the picture in `accelerate` is from the C++ renderer. This one adds tiles instead.
6. **`image runtime ... anim` tosses twice**: the picture can come from one theme and its animation from the other.
7. **`.index` is 0 almost everywhere**, so a pattern cannot tell which round it is in.
8. **Changing themes is hidden.** No word in the language refers to it.

## The changes

In order of how much each helps. "Loads" says what happens to old text.

### 1. Seconds

```text
before  every 64f { caption primary chance words }
after   every 0.53s { caption from theme 1 chance words }
```

`s` works wherever `f` does, and is rounded to the nearest frame at 120 a second. `f` stays, for exact work. An input
can be a time too, so `every [cut]f` becomes `every picture_time`. Like everything else, these seconds stretch if the
show's `fps` is not 120.
*Loads:* yes.

### 2. `->` only means from-to

```text
before  every 8f  { image secondary zoom [min(0.9, depth * 1.6) * fast.progress] }
after   every 0.07s { image from theme 2 zoom 0 -> [min(0.9, depth * 1.6)] over fast }

before  draw prev          zoom [depth / 2 + depth / 2 * this.progress]
after   draw under zoom [depth / 2] -> depth
```

`zoom A -> B` needs no `curve` and no round brackets, and either end can be a sum. That removes four of the six
`.progress` sums in the built-ins. Naming a block or a picture is always `as`: `image from theme 1 as bottom`,
`copy top as under`.
*Loads:* yes. `curve` and `-> NAME` are still read.

### 3. Names that say what they are

| Before | After |
|---|---|
| `primary`, `secondary` | `from theme 1`, `from theme 2` |
| `runtime`, `alternate chance 0.5` | `from either theme`, tossed once for the picture and its animation |
| `alpha`, `brightness` | `opacity` |
| `env in 8f hold 16f out 8f` | `fade in 0.07s hold 0.13s out 0.07s` |
| input `cut` | `picture_time` |
| input `calm` | `rarity`: more of it makes holds rarer, which `calm` had backwards |

*Loads:* yes. But a show that saved a value for `cut` or `calm` keeps it under a name the new built-ins do not read.

### 4. Say what looks wrong

Old text must go on loading, so a line that plays but cannot mean what it says gets a **note** with its position:

- two pictures in one place
- an `every` that does not fit its block
- an option that does nothing there, or replaces an earlier one
- text after the first pattern

New forms are strict: parts joined by `then` that do not add up are refused. Errors say what to type:

| Written | Before | After |
|---|---|---|
| `every 2 seconds` | expected 'f' after frame count | a length needs a unit: `2s` is seconds, `2f` is frames (120 a second) |
| `spiral speed knob` | expected a modulator (literal \| curve A -> B \| [expr]) | unknown name 'knob' (declare it with ...) |
| `spiral speed 3 * 2` | unknown statement '' | '*' does not belong here (sums go in square brackets ...) |
| a missing `}` | unknown statement '' | the `{` at 1:19 is never closed |

Options may come in any order, and `chance 0` and `chance 1` mean never and always, as they already do for inputs.
Before, they meant 1% and 99%.
*Loads:* yes.

### 5. A speed-up whose numbers are true

```text
before  every ramp 56f -> 12f steps 140 ease early -> cut {
after   every 0.296s -> 0.0633s ease early {
```

The ends are the real lengths, and the number of steps follows from them. These two give exactly today's 140 cuts. The
rounder `0.3s -> 0.063s` moves 12 of them by one frame.
*Loads:* yes, `every ramp ... steps N` still sets the steps by hand. One reading changes: `every 240f -> 24f {` was
accepted as a steady beat *named* `24f`, and now speeds up.

### 6. `then`

```text
before  pattern slow_flash for 1536f loop 2 seq {  pattern slow for 1024f { .. }  pattern fast for 512f { .. }  }
after   pattern slow_flash for 25.6s {  pattern slow for 8.53s { .. }  then pattern fast for 4.27s { .. }  }
```

`then` stands where the reader looks for it, and works in any block; `seq` only worked on `pattern`. A shorter chain
repeats until its block ends, so this `loop 2` is not needed.
*Loads:* yes, `seq` is still read.

### 7. `usually` and `sometimes`

```text
before  burst -> rapid period 8f chance 1/[calm] cooldown 64f duration 64f..128f {
          base { .. }
          burst { .. }
        }
after   usually { .. }
        sometimes chance 1/rarity every 0.07s for 0.53s..1.07s cooldown 0.53s { .. }
```

The same mechanism. `enter` has no new form: what stands directly in `sometimes` already runs once.
*Loads:* yes, `burst` is still read.

### 8. `new theme`

See [below](#where-changing-themes-belongs).

### 9. `.index` counts

`every 2.5s as round { image from theme 1 zoom [round.index / 4] }` comes closer round by round. The parser writes it
out as a sum over the outer clock, so it costs nothing where it is not used. This is the one change for agents alone;
it turns the worst workaround in their report into two words.
*Loads:* yes. An old pattern that read `.index` of an `every` or a `loop` got 0, and now gets the count.

## Where changing themes belongs

**Today**, at this commit, every pattern asks, at the start of each round; the parser adds the request and nobody can
see it. The player ignores it until the present pair has stayed 2048 frames, then grants three in four.
`theme_seconds` is in the contract but the player does not read it yet. So the length of a pattern decides how often
themes change:

| If it keeps playing | Average | Shortest | 1 in 20 is longer than |
|---|---|---|---|
| `simple`, `accelerate`, `super_fast` | 23 s | 17 s | 51 s |
| `slow_flash` | 34 s | 26 s | 77 s |
| `sub_text`, `flash_text`, `animation` | 20 s | 17 s | 34 s |
| `super_parallel` | 22 s | 19 s | 38 s |

**Proposal: split it.** The owner's suspicion is right: *when* belongs to the pattern, because a change replaces
pictures on screen and only the pattern knows a good moment. *How often at most* belongs to the show, because it
depends on the library, the computer and the person watching.

- `new theme [chance P]` asks at that moment. Directly in the outermost pattern that is the start of each round.
- The show's `theme_seconds` is the only limit. The player grants a request when the pair has stayed that long and the
  next theme has loaded. With 0, every request counts as soon as a theme is ready. That is the agent's "change now",
  without another word.
- The hidden toss leaves the player. A pattern that never says `new theme` is read as if it began with
  `new theme chance 0.75`, so old patterns change themes as they do now. `new theme chance 0` keeps them for good.
- A request that comes too early is dropped, not saved: saving it would swap pictures in the middle of a cut.

All eight files say `new theme chance 0.75`, which is today's timing made visible.

**One thing to decide.** `super_fast` once changed themes after each hold ([older ideas](intent-screenplays.md)).
Moving the line inside `usually { }` does that, at most once in `theme_seconds`. It changes the pattern, so the file
does not.

## Where the two readers conflict

| | Beginner | Agent | Choice |
|---|---|---|---|
| Time | seconds | exact frames | Both are read. The built-ins use seconds. The price is numbers like 0.53. |
| Wording | sentences | short and regular | Sentences. A few more words cost an agent nothing. |
| Power | words for looks: "melts", "comes closer" | smaller parts: choose apart from draw, events, waves | Neither. Each look gets a comment; the parts already there get better names. |
| Mistakes | refuse | refuse, all at once | Notes for old text, refusal for new. Still one error at a time. |
| Speed-up | real lengths | control of the steps | Real lengths; `ramp ... steps` stays for the other. |

They agree on the most important point: do not accept a line in silence that does not do what it says.

## What it costs

| | |
|---|---|
| Parser | 1363 lines to 1581: 309 added or changed, 91 removed |
| Program | +20 KB (19,968 bytes, a tiny program around the parser, `--opt z --lto full`). The parts cannot be priced one by one: leaving out any one saves about 4 to 6 KB. |
| Dropping `burst`, `ramp`, `seq` and `env` | saves about 6 of the 20 KB, and those old patterns stop loading |
| Player | the toss leaves `Host.change_themes` |
| Per frame | no difference beyond the noise: 0.1 to 0.3 µs, and about 2 µs for `accelerate`, before and after |
| Memory | about 110 KB less for `accelerate`: its 140 coin tosses no longer carry a table of 100 numbers each, twice (worked out from the code) |
| Tests | those that pin old error texts, the hidden theme toss and the random order need new expected values |

If only part of it is wanted, take 1, 2 and 4. They remove most of what stopped either reader.

## Not done, and why

- **`anim every 4th` in `accelerate` is still wrong.** The file says what really happens. The fix is one line, one
  counter shared by all the steps, and was tried: 502 of 2048 frames then move in every run. It changes the look, so
  it is the owner's call. I would take it.
- **The two picture lines of `accelerate`** still need a sum with `.progress`.
- **A word on every fourth picture**, which the beginner tried, still needs a `show` window worked out by hand.
- **`beats` still needs a pulsed tone**, so "every 4 beats" fails without one.
- **Left out on purpose**: starting a phrase, events, the drone's live phase, choosing apart from drawing, one side
  shared by picture and word, `sin` and `floor`. Each adds a concept, and no built-in needs one.
- **The agent's best idea is a tool, not grammar**: print, for a pattern, what is chosen and shown when. The harness
  used here does roughly that. It belongs beside the pattern check in `tist`, not in the player.
- **The language guide and reference** are not rewritten; that waits for the decision.

## Reading the new files again

I read all eight as the beginner would. I also wrote them, so this is not a true cold reading. Someone who has seen
neither version should do it before anything ships.

**Clearer:**

- `simple`, `sub_text` and `super_parallel` can be told back from the text alone, apart from the points below.
- `super_fast` gains most: "usually ... sometimes" says what it does, where `burst` said the opposite.
- `slow_flash` reads as slow, then fast.
- Every length can be pictured: 0.8s is nearly a second.

| In the eight files, without comments | Before | After |
|---|---|---|
| Lines | 93 | 104 |
| Sums in `[ ]` | 11 | 7 |
| Uses of `.progress` | 6 | 2 |
| Round brackets | 12 | 1 |
| Meanings of `->` | 5 | 1 |

**Still not clear:**

- `accelerate` is better at the top and no better in the middle. `origin`, and a zoom that starts from a moving point,
  stop a sixth-grader. The comment helps; the line does not explain itself.
- `0.53s`, `0.0633s`, `0.0625 -> 0.1875`: easier than `64f`, but the reader still asks why not half a second. The
  answer is that the timing had to stay. Round numbers would be a change of tempo, and the owner's to make.
- `min(0.9, depth * 1.6)` in `slow_flash`.
- `chance words` still reads oddly. Only the comment on the input rescues it.
- `new theme chance 0.75` does not say when. One has to know that a line directly in the pattern runs at its start.
- `copy top as under` with `draw under` can be followed because of its comments. The mechanism is still a mechanism.
- `caption`, `subtext` and `word` can only be told apart by their comments.
- `offset 0.27s` was half understood before and still is.

So the files are clearer in what happens and how fast, and only a little clearer in how a picture moves.

## How this was checked

- The trial parser was written in a scratch copy, outside the repository. It carries all nine changes.
- **Old text:** a pattern that uses every statement gave the same tree as before, once the hidden toss and the
  two-sided toss were switched back. The hashes that pin how the eight built-ins look also passed that way. All eight
  built-ins and the five files in [patterns/](patterns/) load without a note.
- **New files:** each played beside its built-in for five rounds, then three more with every input moved. Every
  choice, draw and number was compared on every frame. For `simple`, `sub_text`, `animation` and `super_fast` this
  was with the picture and its animation still tossed apart, as today. With one toss, which side each comes from
  differs by design.
- **Theme timing** is a simulation of the rule, not of the player, and assumes the next theme is always ready.
- **Not checked:** real pictures, a screen, or a real beginner.
