What the C++ version has to reproduce, written by the Blood program in blood/golden. To write it again, from blood/:

  blood build golden.main --opt z -o ../build/blood/golden.exe
  ../build/blood/golden.exe ../next/golden

A line is a record and a tab goes between its fields; \n \t \r \\ stand for themselves inside one. Numbers that have to be
right to the bit are written as their bits: 8 hexadecimal digits for an f32, 16 for an f64. A sum is the low 32 bits of
FNV-1a (64 bits) over the text.

random.txt    Raw draws, limits, fractions and places for captions; then what the bank's own choices come to.
lang.txt      Pattern text, and either the refusal with its line and column, or everything that was read.
lang_fuzz.txt The same for built-in patterns with pieces missing, doubled, swapped or replaced: line N is seed N.
patterns.txt  Every built-in pattern by itself: ten sums of ten frames in a line, and each fiftieth frame in full.
engine.txt    Two whole shows with changes made while they run, in the same form. blood/golden/shows.blood says what happens when.
drone.txt     Samples: each named drone, and one bed through every change.
settings.txt  A settings file, a change, what the file reads as, what the two make together, and the file after saving.
wire.txt      Requests as they are understood from here and from a remote, answers as they are sent to each, pairing codes.
schema.json   The schema of a show.
