# Pattern design

What the built-in patterns are for, how well each does it, what is missing, and what to change.
Nothing here is in the player yet: proposed patterns are files in [patterns/](patterns/), and the
built-ins are unchanged.

> **Decided since.** The eight originals stay the defaults and keep their look. There is no flash guard: flashing is
> part of what this is, and the warning belongs in the README. Words that pass too fast to read are intended. The files
> in [patterns/](patterns/) are suggestions to try, nothing more. What the player takes from this study is the spacing of
> repeats.

**The goal**, in the owner's words: "patternings and images in ways that maximize absorption in a
way that doesn't have … semantic satiation".

**In short**

- Three patterns cut fast enough to break the published flash limit. Fix that first.
- Almost no text is readable: only 8.5% of the default mix has a legible word on screen for 180 ms
  or more, and no pattern shows a whole readable phrase.
- Nothing stops a phrase returning after a single other one, and nothing ever rests.
- Four edited patterns, one new one and five small player changes cover these.

## How to read the numbers

- **Measured**: a simulator ran the real parser, scheduler and theme bank for 5 minutes on each of 4
  seeds (the mix: 20 minutes on 6 or 8). Media was fake: 4 themes, each with 60 pictures, 4 animations
  and 20 phrases. "Small library" means 3 themes of 8, 2 and 5. Times are for 120 frames/s.
- **Modelled**: flash counts give each picture a random brightness. They are not a safety test.
- **Read**: from code. **Guess**: a step from evidence to a setting.
- No viewer, headset or real library was tested. The simulator is not in the repository.

## What the evidence supports

Studies are linked by PubMed number. [PubMed](https://pubmed.ncbi.nlm.nih.gov/) abstracts were read for
nearly all of them, full text for a few. **No study tested a display like this one**, so every setting
here is a starting point to tune.

| Finding | Strength | What it means here |
|---|---|---|
| Repeating a word many times close together weakens its meaning for a while: 30 repeats against 3 ([29375411](https://pubmed.ncbi.nlm.nih.gov/29375411/), [doi](https://doi.org/10.3389/fpsyg.2017.02117)) | Moderate; small effects, some nulls, mostly active tasks | Space phrases out |
| Mixing other items in did not prevent it: a repeated category label slowed responses, while different examples of the category stayed fast ([20156620](https://pubmed.ncbi.nlm.nih.gov/20156620/), [doi](https://doi.org/10.1016/j.cogpsych.2010.01.003)) | Moderate; one lab | Vary the wording, not the font |
| Many different items on one theme also tire, and a new category releases it ([28771087](https://pubmed.ncbi.nlm.nih.gov/28771087/), [doi](https://doi.org/10.1080/17470218.2017.1363793)) | Moderate; active task | Keep moving between themes |
| Repeats spaced by up to 16 items feel truer than close ones; past that the gain falls ([35533415](https://pubmed.ncbi.nlm.nih.gov/35533415/), [doi](https://doi.org/10.1016/j.cognition.2022.105157)) | Moderate; statements of fact | Hold a phrase back for about 16 others |
| Liking rises with repeats, then falls, for pictures ([28263645](https://pubmed.ncbi.nlm.nih.gov/28263645/), [doi](https://doi.org/10.1037/bul0000085)) | Strong | Repetition is useful in moderation |
| A picture is understood in about 100 ms and needs about 300 ms more to be kept ([1003124](https://pubmed.ncbi.nlm.nih.gov/1003124/)) | Strong | Under 100 ms is texture |
| Pushing reading well past about 250 words a minute costs understanding ([26769745](https://pubmed.ncbi.nlm.nih.gov/26769745/), [doi](https://doi.org/10.1177/1529100615623267)) | Strong | About 200 to 250 ms a word, in order |
| Responses fade with fast repetition and recover with rest or something different ([18854219](https://pubmed.ncbi.nlm.nih.gov/18854219/), [doi](https://doi.org/10.1016/j.nlm.2008.09.012)) | Strong in general | Rest matters; accents must be rare |
| A coherent story holds attention far better than meaningless speech ([26961961](https://pubmed.ncbi.nlm.nih.gov/26961961/), [doi](https://doi.org/10.1523/JNEUROSCI.2942-15.2016)) | Strong for stories; a guess here | Phrase and picture from one theme |
| Rhythmic drumming felt more unifying than arrhythmic ([42262149](https://pubmed.ncbi.nlm.nih.gov/42262149/), [doi](https://doi.org/10.1111/nyas.70316)) | Weak; 27 people | Steady beat, varied content |
| In trance, hearing areas grew *less* connected ([26108612](https://pubmed.ncbi.nlm.nih.gov/26108612/), [doi](https://doi.org/10.1093/cercor/bhv137)) | Weak; 15 practitioners | Constant novelty may work against absorption |
| A sound timed with a visual change makes it stand out ([18823194](https://pubmed.ncbi.nlm.nih.gov/18823194/), [doi](https://doi.org/10.1037/0096-1523.34.5.1053)) | Strong for search tasks | Sound could mark a phrase |
| Flashing at 3 to 60 Hz can cause seizures, worst at 15 to 20 ([35132632](https://pubmed.ncbi.nlm.nih.gov/35132632/), [doi](https://doi.org/10.1111/epi.17175)); designers should avoid 10 to 20 Hz ([41283196](https://pubmed.ncbi.nlm.nih.gov/41283196/), [doi](https://doi.org/10.1111/epi.18702)) | Strong | A requirement, not a preference |

Weak or contradicted, so not designed for: invisible or subliminal text, brain rhythms driven by
flicker or binaural beats, and matching challenge to skill (flow).

### The flash limit

[WCAG 2.3.1](https://www.w3.org/WAI/WCAG22/Understanding/three-flashes-or-below-threshold.html) and
[ITU-R BT.1702-3](https://www.itu.int/dms_pubrec/itu-r/rec/bt/R-REC-BT.1702-3-202311-I!!PDF-E.pdf) allow
at most three flashes in any second. One flash is a pair of opposite brightness changes over more than
about a quarter of the screen, so full-screen cuts between bright and dark pictures make one flash per
two cuts. Cuts at least **175 ms apart (21 frames at 120/s)** stay within the rate whatever the pictures
are. BT.1702 also warns that more than 5 s of flashing may be risky even within the limit.

## Is it about satiation?

Partly.

- **Right:** satiation is real, and today's phrase picker invites it. In the small library one phrase
  can appear 35 times in a minute in `slow_flash` and 84 times in `flash_text`. Trouble in studies starts
  somewhere between 7 and 30 close repeats.
- **Missing:** the bigger losses come earlier. A word on screen for 25 ms, a caption at 1.3:1 contrast or a
  67 ms picture never delivers a meaning that could wear out.
- **Wrong if taken to the limit:** repetition is also what makes a phrase familiar, liked and believed.
  The target is spaced and reworded repetition, not none.
- **Unproven:** that satiation reduces absorption, or that the eight patterns were made to avoid it.
  Nothing in the code or documents says so; they vary rhythm.

## The axes

The first is a gate: a pattern that fails it should not ship. The rest score 0 to 3, 3 best.

| Axis | Why it counts | 3 | 2 | 1 | 0 |
|---|---|---|---|---|---|
| **Flash** (worst flashes in a second) | Safety | up to 1.5 | up to 3 | | **over 3: fails** |
| **Pictures land** (time on screen) | Unseen pictures carry nothing | 400 ms or more, clear | seen but layered, or most of the time | in part | mostly under 100 ms |
| **Words land** | Same | whole phrase | word by word at 200 ms or more | slower to follow | unreadable |
| **Agreement** (added) | Phrase and picture reinforce each other | same theme always | 90% | | chance |
| **Rest** (added as its own axis) | Habituation recovers with rest | slow, mostly wordless | long wordless spells | short ones | none |
| **Change** | Surprise and shifts of pace on a steady beat | by lot, or a full arc | two speeds | alternating beat | flat |
| **Sound** | Sound can mark what matters | timed to a phrase | | | none |

Satiation is not a pattern score. How soon a phrase or picture returns depends on how the player picks
it, almost regardless of pattern, so it is fixed there (see below). It is shown as a count instead.

Left out: *depth*, because on a desktop the scene-wide approach in `accelerate` does not show and no
headset was tested; *visual load*, because no evidence ties a layer count to absorption.

## Scorecard: the eight today

"Repeats" is the most often any one phrase appeared in any minute, for the medium and small library.

| Pattern | What it is really for | Flash: worst / modelled share of seconds over 3 | Pictures | Words | Agreement | Rest | Change | Sound | Repeats |
|---|---|---|---|---|---|---|---|---|---|
| `accelerate` | Build-up | **fails: 8.5 / 13%** | 1 | 0 | 0 (64%) | 1 | 3 | 0 | 12 / 21 |
| `slow_flash` | Contrast of slow and fast | **fails: 7.5 / 17%** | 2 | 1 | 2 (99%) | 0 | 2 | 0 | 15 / 35 |
| `super_fast` | Surprise: a held picture out of a blur | **fails: 8 / 20%** | 1 | 0 | 0 (61%) | 1 | 3 | 0 | 8 / 24 |
| `simple` | A steady base | 3 (1.5 / 0) | 3 | 0 | – | 0 | 0 | 0 | 24 / 65 |
| `sub_text` | Text as wallpaper | 3 (1.5 / 0) | 3 | 0 | – | 0 | 0 | 0 | not counted |
| `flash_text` | Melting from one picture to the next | 3 (1 / 0) | 3 | 2 | 2 (97%) | 0 | 0 | 0 | 27 / 84 |
| `super_parallel` | Blending several pictures | 2 (2 / 0) | 2 | 2 | 0 (62%) | 0 | 0 | 0 | 10 / 20 |
| `animation` | A moving picture as the subject | 2 (2.8 / 0) | 2 | 0 | – | 0 | 1 | 0 | 16 / 49 |

- Flash: "worst" assumes neighbouring pictures alternate light and dark. The cut rates are measured; the
  rest is arithmetic. Brightness changes inside an animation, saturated red, and the words are not
  counted. A single title covers less than a quarter of a desktop screen.
- Agreement of about 62% is what chance gives with four themes, because both sides sometimes hold the
  same one. "–" means no readable text to agree with.
- Captions are black at 15% opacity: 1.3:1 on mid-grey, where 3:1 is the usual minimum. Subtext is as
  faint, and replaces 16 phrases every 267 ms. Both are texture.
- The default mix gives `slow_flash` 37% of the time and four patterns only 4 to 5% each, because long
  patterns may repeat. Equal weights do not mean equal time.

**Overlap.** `simple` and `sub_text` have the same picture schedule: 533 ms cuts, side chosen by lot, every
third one animated. Only the faint text differs. `flash_text` and `super_parallel` are cousins, but a
dissolve and a stack look different enough to keep both.

## What is missing, most important first

1. **A flash limit.** No pattern, setting or check has one, and patterns count frames, so even a safe file
   doubles its rate at `global_fps` 240.
2. **A readable phrase.** No built-in uses `line`. It would not help yet: text files are stored with each
   line broken in two, and `line` shows one half at a time (read, and seen on screen). The title's shadow is
   also drawn 20% larger than the words, so over a light picture a phrase turns into two overlapping ones.
3. **Distance between repeats of a phrase.** A title only avoids the last phrase; a caption avoids nothing.
4. **Rest.** Every pattern moves and cuts without a pause, and six of eight always show text.
5. **Distance between repeats of a picture.** The last 8 rank lower, which is half a second in `super_fast`.
   Only about 21 pictures per theme are in memory, so a bigger folder does not help within a minute.
6. **More than one wording of an idea.** The evidence favours this over changes of look.
7. **Words and pictures from the same theme** in `accelerate`, `super_fast` and `super_parallel`.
8. **Sound.** No built-in uses it. The grammar already can (`audio primary` beside a `line`), but a theme's
   sounds are one pool, so a short chime cannot be told from a long bed.

Not a pattern's job: the shape of a whole session. The playlist already does that with programs.

## Player changes

In order. Each is the smallest rule that covers built-in and custom patterns alike.

1. **Cut guard.** When the visible pictures change by 30% or more in one frame, and less than 175 ms has
   passed since the last such change, keep drawing the previous picture layers until it has. It works in
   time, on what is drawn, so it also covers ramps, theme changes, `show` windows and any frame rate. A
   guard on picture *selection* was tried and missed `accelerate`, whose ramp cuts each have their own
   register. It does not cover flashing inside an animation file, fast fades, or words.
2. **`line` shows the whole phrase**, line break included, and drops words left over from a `word`.
3. **Title shadow the same size as the title**, offset by about 1%. On a light picture the default pink has
   1.0:1 contrast, so the edge is what makes it legible. In screenshots this was the largest gain in
   legibility.
4. **Holdback by theme.** A phrase does not return until 16 others from its theme have been shown, or
   three-quarters of them if there are fewer. Titles and captions share the count; subtext stays out of it,
   or one refill would empty it. Pictures use the same rule over those in memory.
5. **Wordings.** In a text file, `drift down | sinking | going under` is one phrase with three wordings. Each
   showing uses the next one, and the holdback counts them as one. With five phrases of three wordings,
   each exact wording appears a third as often (arithmetic, not simulated). A line that already contains
   `|` would change meaning.

| Simulated on today's eight patterns | Before | After |
|---|---|---|
| Cut guard: most cuts in a second (`accelerate` / `slow_flash` / `super_fast`) | 17 / 15 / 16 | 6 / 6 / 6 |
| Cut guard: modelled share of seconds over 3 flashes, default mix | 10% | 0% |
| `line`: showings that contain the whole phrase (`simple` below) | 13% | 100% |
| Holdback: phrases in between, lowest 5% of repeats (`simple`) | 0 | 15 |
| Holdback: most showings of one phrase in a minute (`simple`) | 24 | 13 |
| Holdback: time until a picture returns, median (`simple`) | 19 s | 40 s |

Six cuts in a second is three flashes: exactly at the limit, not under it. In the small library holdback
helps less, because there are only five phrases (65 showings a minute become 48). More lines, or more
wordings, are the cure there.

## Recommended set

| Pattern | Change | Reason |
|---|---|---|
| [`accelerate`](patterns/accelerate.pattern) | Cuts of 792 → 200 ms; each word stays for its cut; no `anim every 4th` | Flash; words |
| [`slow_flash`](patterns/slow_flash.pattern) | Fast part cuts at 200 ms with a word on each cut, for 4 s; no captions in the slow part | Flash; gives 8.5 s without words |
| [`super_fast`](patterns/super_fast.pattern) | Cuts of 200 ms; holds of 0.8 to 1.6 s that carry a whole phrase | Flash; the hold is where meaning lands |
| [`simple`](patterns/simple.pattern) | A whole phrase for 1.1 s in every 2.1 s, with pictures of its own theme, changing theme halfway | Phrase; agreement |
| [`settle`](patterns/settle.pattern) **new** | One picture every 10 s, melting, swelling and receding; one phrase for 2 s | Rest |
| `sub_text` | Weight 0 by default | Same pictures as `simple`, with text nobody can read |
| `flash_text`, `super_parallel`, `animation` | Keep | Safe and distinct |

Only one new pattern is proposed. The other holes are in how the player picks and draws things, and a
pattern that hid them would leave custom patterns with the same fault.

| Measured, medium library | Before | After |
|---|---|---|
| `accelerate`: most cuts in a second | 17 | 5 |
| … median time a word is up | 25 ms | 283 ms |
| … median time until a picture returns | 3.0 s | 9.4 s |
| `slow_flash`: most cuts in a second | 15 | 5 |
| … time a word is up | 133 ms | 200 ms |
| … time with text on screen | 100% | 32% |
| … median time until a picture returns | 1.5 s | 12 s |
| `super_fast`: most cuts in a second | 16 | 6 |
| … median time the text is up | 67 ms, a word | 1200 ms, a phrase |
| … text and picture from one theme | 61% | 100% |
| `simple`: time with a readable phrase | 0% | 50% |
| … most showings of one phrase in a minute | 24 | 6 |
| `settle`: hard cuts / pictures a minute / longest wordless spell | – | 0 / 6 / 8 s |
| **Mix:** most cuts in a second | 17 | 6 |
| … modelled share of seconds over 3 flashes | 10% | 0% |
| … time with a legible word or phrase up for 180 ms or more | 8.5% | 47% |
| … time with any text at all | 78% | 53% |
| … median time until a picture returns | 3.4 s | 15 s |
| … the same, lowest 5%, with guard and holdback too | 0.7 s | 4.9 s |

- "After" for `simple`, `super_fast` and `settle` needs player change 2. Without it they show half phrases.
- The sixth cut in a second comes from theme changes landing in the middle of a cut. With the cut guard the
  shortest gap is 175 ms; without it, it is still 50 ms.
- `settle` would take 21% of the mix at equal weight. It opens from black, because a dissolve has nothing to
  dissolve from the first time.
- Costs: `accelerate` now always shows a word, and still pairs words with pictures by chance. Its peak is
  much calmer, which may be missed.
- `settle` swells about six times a minute, near a slow breath. Slow *voluntary* breathing has calming effects
  ([30245619](https://pubmed.ncbi.nlm.nih.gov/30245619/), [doi](https://doi.org/10.3389/fnhum.2018.00353)); that
  anyone breathes along with a picture is a guess.

Scores after the changes, by the same rules:

| Pattern | Flash | Pictures | Words | Agreement | Rest | Change | Sound |
|---|---|---|---|---|---|---|---|
| `accelerate` | 2 | 2 | 2 | 0 | 0 | 3 | 0 |
| `slow_flash` | 2 | 2 | 2 | 2 | 2 | 2 | 0 |
| `super_fast` | 2 | 2 | 3 | 3 | 1 | 3 | 0 |
| `simple` | 3 | 3 | 3 | 3 | 1 | 1 | 0 |
| `settle` | 3 | 3 | 3 | 3 | 3 | 0 | 0 |

Try one with `trance --pattern=docs/patterns/settle.pattern SESSION.json`. The files assume 120 frames/s.

## Open questions

- Does any of this deepen absorption? The cheapest test is blind: two settings, 5 to 10 minutes each, over
  several days, with the same short rating afterwards. Holdback of 1 against 16 is a good first pair.
- Is some monotony helpful? The one brain study of trance suggests it. `settle` against `simple` would tell.
- Real pictures: how often do neighbours differ enough in brightness to flash? Measuring the drawn frame
  would replace the model here, and could later relax the guard for similar pictures.
- Animations can flash by themselves, and saturated red has its own rule. Neither is checked.
- Spiral stripes: smooth one-way drift is exempt in BT.1702, but a paused spiral is a still stripe pattern.
- A headset picture may fill the view, which removes any allowance for small areas.
- How long pictures and phrases stay worn out between sessions. The player remembers nothing after it quits.
