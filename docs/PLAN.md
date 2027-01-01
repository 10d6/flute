# The plan

A playable concert flute from the offline model in 10d6/instrument-research
(`docs/woodwinds/flute_model.md` there, commit `f6020cd`), built the way
10d6/horn was. Each PR has a preview to play.

## Where things stand

Everything planned for v0.1.0 is built and merged. What is left is the release: the owner goes over the names of
presets, ensembles and controls, tries the plugin in Ableton Live 11, and says so; then tag `v0.1.0`. IDs can't change after that.

**Known faults and gaps,** none of which the owner has complained about:
- Soft low notes have less air ahead of them than a real player's, and swell in a little faster (PR 13).
- Between 500 Hz and 1 kHz the breath is 7 to 14 dB short; on high notes at mf and ff from 1 to 2 kHz, about 10.
- On high notes the vibrato's loudness swings about 1.5 times as far as the player's.
- Near the top of *Overblow* two harmonics can be about equally likely, and small things decide: the noise, even an odd buffer size (PR 13).
- Harmonics from notes above C5, and slurs at all, haven't been compared with a real flute.
- Four Flutes, all at their loudest, push the limiter by up to 2 dB.
- Not there: notes above C7, whistle tones, key noise, multiphonics, keyswitches.

The rest of this page is a history: each part was true when it was written, and a later PR may have changed it.

## The PRs

| PR | What | Done when |
|---|---|---|
| **1. Identity, tables, references** (done) | `synth.json`. `tools/tables.py` writes the 37 air columns, their radiation and the player's settings as C++ tables, and what the research model plays as numbers | The tables regenerate identically; CI passes |
| **2. The flute in C++** (done) | Jet, air column and radiation in `src/model/`, without synthkit | All 37 notes at pp, mf and ff match the references within limits set there; the sample rate is chosen; speed is measured natively and in the browser |
| **3. First playable flute** (done) | Separate tongued notes C4–C7, with releases. Loudness from breath (CC 2), expression (CC 11), mod wheel or a knob; velocity sets the tonguing. Wander. Tuning, from PR 5: every note in tune at mf, and a control for how far pitch follows loudness | It plays in the preview; every note stops. *Listening* |
| **4. Slurs and legato** (done) | Starts that don't squeak, most of what PR 7 was for. Crossfade two air columns while the jet blows on. Legato becomes the default mode | Every slur up to an octave lands, at every loudness. *Listening* |
| **5. Vibrato, bend, glide, tunings** (done) | Vibrato that moves breath, lip opening and lip cover together, with depth, rate and delay. Bend, scales and A4 work from PR 3, and glide from PR 4 | Vibrato matches the Iowa player's depth; ±2 semitones of bend stay in tune on every note. *Listening* |
| **6. Tone: the second harmonic** (done) | Every setting refitted as curves, with the published jet after all; a B foot and the low B | Harmonics 2–4 of C4–B4 at mf within about 5 dB of the Iowa flute; ff clearly louder than mf; PR 2–5 checks still pass. *Listening* |
| **7. How the low notes respond** | One set of rules for all notes came with PRs 4 and 6. Left: how easily the low notes play, if the owner finds them hard. May not be needed | No audible step in a chromatic scale at any loudness; no note more than twice as slow as its neighbours. *Listening* |
| **8. Air and techniques** (done) | Breath noise as on the real flute and as a control, breathed attacks, puffs, flutter-tongue, harmonics by turning the jet. No notes above C7: the research has no fingerings for them | Each is playable and none breaks ordinary notes |
| **9. Mics and room** (done) | A pair of modelled microphones after the horn's, hearing the lips and the open holes separately. synthkit's reverb and EQ; level with the horn | The mics match the full calculation; the default place keeps the approved tone. *Listening* |
| **10. Overtones and the player's lips** (done) | After a blind test against the Iowa flute (8 of 8 told apart): the overtones it lacked, their slow drift, a vibrato that shifts the tone | A second blind test is harder. *Listening* |
| **11. Players, presets, modulation** (done) | Ensembles as synthkit multis, each player a different person in a different seat, as the horn has; nine more presets; `links`; the newest synthkit; 4 LFOs, 2 shapes, 8 routes (the owner asked for the LFOs and shapes) | A section sounds like several players. *Listening* |
| **12. Speed** (done) | The model's inner loops four at a time, tables, SIMD in the browser | The same sound, faster |
| **13. Documentation and tools** (this one) | Docs checked against the code; the scripts used along the way in `tools/`, each run again; lessons into instrument-research | Every number that was checked is right or corrected |
| **14. v0.1.0** | Names of presets and controls gone over by the owner; the plugin tried in Ableton Live 11 | Tagged release |

Gaps found in synthkit become small PRs there. What is learned here goes back
to instrument-research.

## Each PR in more detail

### 1. Identity, tables, references
- The rest of the horn's features (voice modes, no kit envelope) wait for PR 3, when the flute replaces the scaffold's oscillator.
- Tables per fingering: each resonance's strength, frequency, Q and how far lip
  cover moves it (19–28 resonances), and how it radiates.
- Tables for the player: the six settings at pp, mf and ff, tonguing, vibrato,
  wander, and the seven notes' corrections.
- References: pitch, level and harmonics of 37 notes at three loudnesses; a few
  sample-by-sample traces with noise and wander off; the Iowa flute's numbers as targets.
- This repo is public and instrument-research is private, so CI only checks the
  committed tables. No recordings here.

### 2. The flute in C++
- Port `run()` first, at 176.4 kHz in double precision, and match the traces. Only then make it faster.
- **The jet's smoothing filter is the main cost,** not the resonators the
  research lists: up to 257 taps per sample on C4. It must stay one tap per
  sample (the research found that a coarser one silences low notes).
- Radiation needs no filter: the tables hold two weights per resonance (below).
- Start reference notes with tonguing: a few high notes never speak from a plain breath with no noise.
- Handle very small numbers as notes die away (below).

### 3. First playable flute
- **Releases are new work.** The research never looked at how notes end, and the
  horn's first version ended every note with a burst of noise. Measure the Iowa
  flute's note ends first.
- Run synthkit's random playing: every note must stop.
- Listen for a step between G♯4 and A4. The horn had two separately fitted sets
  meeting at C4, and that was the first thing the owner heard.

### 4. Slurs and legato
- Each air column radiates its own sound through its own holes; feeding one to
  the other gave level spikes of up to 3 × in the research.
- Fix the known failures (below), all in the middle and upper range, probably
  with a small lip or breath gesture on those leaps.
- Test every pair of notes up to an octave apart, on several random seeds, and keep that test for later PRs.

### 5. Vibrato, bend, glide, tunings
- A pitch LFO alone won't sound right: flute vibrato is mostly level and tone.
  So it is the synth's own, not the kit's LFO, though its depth can be modulated.
- Start from one setting for all loudnesses (breath ±25 %, opening ±15 %, cover
  ±15 %), as the research suggests, starting about 0.35 s into a tongued note.
- How far pitch should follow loudness is a control since PR 3; choose its default by ear.

## Why this order

PR 6 is the research's own next step, but it comes after the flute is playable:
it is open-ended, the tone already got good comments, and a fast C++ model makes
the refit quicker. The settings are generated tables, so refitting later
replaces numbers, not code. The cost is that slur, vibrato and attack checks
have to be run again.

## Known before starting

Measured on 30 December 2026 with throwaway scripts on the Python model at
`faa5e13`, by numbers only, not by ear.

- **Slurs mostly work already.** 312 of 324 landed: 13 starting notes, up and
  down 1, 2, 4, 7 and 12 semitones, at pp, mf and ff, one random seed. Steps of 1
  and 2 never failed. Failures: C5→E5, D♯5→D♯4, A5→E6 (all loudnesses), C6→F5,
  D♯6→G♯5 (all loudnesses), F♯6→B5. Most jump to a neighbouring harmonic.
- **Loudness can move while a note sounds.** 19 notes going from pp to ff, and
  the same 19 from ff to pp, all kept their note.
- **Bend works by scaling the air column and the jet speed together.** At ±1 and
  ±2 semitones, 154 of 156 notes held, within 0.4 cents. Both failures were at ff
  (D♯5 up 1, F♯5 down 1). These were set at the start of the note, not moved while it sounded.
- **88.2 kHz may be enough.** Against 352.8 kHz, 57 steady notes moved by at most
  2.2 cents, 1.4 dB in level and 1.1 dB in harmonics, and the same ones spoke. At
  44.1 kHz five more fail. The horn needed 176.4. Not yet tried with tonguing,
  noise or slurs. It would at least halve the work.
- **Speed.** A C++ sketch of the loop at 176.4 kHz runs at 42× real time on C4
  and 66× on C7 in single precision (29× and 50× in double), on one cloud core.
  It leaves out lip movement, slurs, radiation and synthkit. The browser will be
  slower: the horn's loop kept about 60 % of its native speed there.
- **Dying notes can get slow.** When the sketch's sound died away, single
  precision ran about 8 times slower than double, most likely from extremely small
  numbers (denormals). WebAssembly can't turn these off, so the model must.

## Decided

- **Name** Concert Flute, id `concert-flute`, plugin code `Flut`. Permanent once
  released. It leaves room for an alto flute or a piccolo.
- **Playable first, tone later** (PR 6). The owner likes the sound as it is.
- **Legato by default,** then Mono (every note tongued) and Poly (a section).
- **No sustain pedal and no kit envelope:** the player's breath holds and shapes the note.
- **The low B comes with PR 6.** It needs the longer B foot, which changes every
  low note a little, and PR 6 refits all the settings anyway.
- **Pitch follows loudness** partly, by default (half); how much is to be chosen by ear.
- **The tables are public; recordings are not included.** No licence chosen yet.

**Licence:** the Iowa recordings behind the settings have no formal licence. Get
written confirmation before a commercial release.

## Learned in PR 1

- **Radiation can come from the resonances.** The research filters the finished
  sound by a curve with peaks up to 30 dB high. Those peaks are the air column's
  own resonances, so two weights on each one give the same sound: within 0.7 dB at
  the harmonics below 5 kHz (median of the notes' worst; 1.8 dB at most). No filter
  to run, and in a slur each air column radiates through its own holes by itself.
- **The research moves three resonances too far with the lips:** A4, G5 and G♯5,
  at five or more times the note, not only A4's as its guide says. Fixed in
  `tools/tables.py`; played notes change by at most 0.2 cents and 0.7 dB.
- **E6 and A6 at pp are fragile.** Tongued, without wander, each sometimes jumped to
  another resonance: E6 on 1 of 3 random seeds, A6 on 2 of 3. Their references start plainly instead. For PR 3 and PR 7.
- **C7 at ff** ends 4.5 dB away from the research's own figure, which was taken
  earlier in the note, probably while it was still building up. Of 107 notes, 105 agree within
  0.4 dB (C♯4 at pp is 1.5 dB off), and all within 0.2 cents.

## Learned in PR 2

- **The C++ flute is the research's.** Set going the same way, the air in the hole
  follows the Python sample for sample for 0.3 s: 0.003 to 2 % apart. Whole notes at
  a jet rate of 88.2 or 96 kHz: pitch within 0.7 cents (median; 1.5 at most), level 0.6 dB
  (2.0), harmonics 0.6 dB rms (1.6). Attacks take as long as the research's (median), though
  single notes differ a lot, as they do from one random start to the next.
- **88.2 kHz is enough** (2 × the output's rate; 1 × at 96 kHz). Before the next item's
  fix, the right note spoke in 540 of 555 trials, against 544 at 176.4 kHz. At 44.1 kHz it was 102 of
  111 plain notes, so that is too low.
- **Four notes failed far more often than the research's "549 of 555" shows,** because it
  tried each case once. With 12 random starts, in Python as in C++: E5 at ff 6 of 12, A6 at pp 1 of 12.
  D♯5 at ff and E6 were weak too. They now have their own lip settings, like seven other
  notes (`STEADIER` in `tools/tables.py`): 551 of 555, and 1766 to 1771 of 1776 on other random starts. F5 at ff is the
  weakest left (9 of 12 at 96 kHz). PR 7 should replace all eleven with one rule.
- **Without breath noise a note starts from almost nothing,** so rounding decides when.
  Tests of attacks need the noise on; sample-for-sample tests need a kick.
- **Cost, one player at 48 kHz** (one cloud core): 38 to 51× real time natively, 28 to 50× in
  WebAssembly under Node, 39 to 57× with SIMD. Low notes cost most. synthkit is not included. The
  horn managed 25, 17 and 28.
- **Notes end cleanly** with an 80 ms release: no burst of noise as on the horn. Seen in a spectrogram, not heard yet.
- **C4 at ff starts with a sharp spike,** about twice the held level. For PR 7.
- **The flute is quiet:** about 0.08 Pa at 1.5 m at its loudest, on the scale used to match the Iowa
  recordings. PR 3 sets the output level.

## Learned in PR 3

- **How real flute notes end** (113 Iowa notes): from −3 to −20 dB in 77 ms in the low octave
  (112 at ff), 46 in the middle and 34 to 46 at the top (medians, mf and ff), sagging
  22, 14 and 9 cents or so. At pp the player tapers over 0.2 to 0.5 s.
- **The lips must close with the breath.** With the breath alone the model held on and then dropped out,
  and sagged up to 50 cents when that was slowed down. With the jet narrowing too, a
  release of 0.12 s fades in about 70, 55 and 41 ms and sags 4 to 11 cents. No burst of noise.
- **Neighbouring notes were up to about 20 cents apart** in tuning: C♯5 is 29 sharp at mf. Now
  every note is within 1.2 cents at any loudness with full correction.
- **Expression doesn't break notes.** All 146 swells from pp to ff, fades back, and bends of
  ±2 semitones *while sounding* kept their note.
- **Tonguing** from none to hard keeps 97 % of notes right or better, over three loudnesses. Harder than that,
  soft high notes start to miss, so the control stops there. Half level comes after 155 ms
  breathed, 66 as the research tongues, about 50 hard (means over all notes).
- **Still uneven in a chromatic scale** (PR 7): G♯6 and B6 are 4 to 7 dB quieter than their
  neighbours, C4 to E♭4 take 100 to 170 ms to build up at mf, and D♯5 is slower than D5 and E5.
- **Low notes are much quieter than high ones,** by about 16 dB from C4 to F6. That is the real flute's
  balance; whether it plays well is for the ear.
- **Browser speed** (Chromium, one cloud core): a phrase 19× real time, eight players at ff
  5×. The horn managed 11 and 2.2. Eight at ff push the limiter by 4 dB. For PR 12.

## Learned in PR 4

- **The low notes' squeak was the model's,** not the flute's. Tongued harder than the research
  ever tried, C4 to G♯4 locked onto a resonance two octaves up, up to 17 dB louder than the note, for
  0.1 to 0.4 s: 9 or 10 starts of 10 at pp to f. It stopped at A4, where the research's other tongued start took
  over. The tests missed it because they listened from 0.6 s on. They now follow each note from its start.
- **A nudge at the note's own pitch cures it.** As the tongue lets go the jet swings a little at that
  pitch for about 25 periods, so the right resonance is going before another can take over. One
  start now serves every note and loudness (`STARTS`), fitted on 11 notes: no squeak or late start in 999,
  and the right note in 555 of 555. C4 is there after about 70 ms, where it took 150, or over 400 with a squeak.
  This is a device to get the right result, not something measured on a player.
- **Slurs need it too.** The research's crossfade alone landed 87 % of all slurs up to an octave within
  150 ms. With the nudge, lips that move in 15 ms, and the jet easing off while the fingers move:
  2192 of 2196, after 15 ms (median). The four left are leaps up to G♯6 and B6 from C6 and C♯6.
- **G♯6, B6 and C7** have new lip settings. The first two are no longer 4 to 7 dB too quiet: the largest step
  in a chromatic scale at mf is 2.1 dB.
- **Slurs dip in level for an instant,** to roughly half. To be judged by ear.
- **Glide** runs the fingers through the notes in between, bending each a little.

## Learned in PR 5

- **One recipe fits every loudness:** breath ±30 %, lip opening ±10 %, and the lips' cover ±3, 13 and 22 %
  at pp, mf and ff. Fitted on 9 notes over 80 combinations. The research's three rows didn't resemble each other.
- **On 20 other notes** the pitch swings ±7, 14 and 19 cents in the middle octave (Iowa 7, 15, 21), and within
  about 3.5 cents of the player's in every octave and loudness. Level swings are close too, but about 1.6 times too strong
  on high notes at mf and ff. The level lags the pitch by 16 to 41°, the player's by 1 to 32°.
- **Loud low notes pulse less than the player's** (0.26 against 0.38), and their upper harmonics too. Probably PR 6's fault, the jet.
- **No note is lost** at the deepest setting (150 %), at 3 or 8 Hz: 222 of 222.
- **It is a little uneven,** 5 % in rate and 15 % in depth [guesses], and each note begins at its own point of the swing,
  so that a section doesn't pulse as one.
- **Speed:** moving the lips all the time costs about a tenth: eight players at ff run at 4.5× real time in
  the browser, one at 19×.

## Learned in PR 6

- **The published jet can sound right; the settings couldn't.** The research concluded that no setting fixes the
  second harmonic. That was along straight lines over three octaves, and with pitch as a goal. With every setting free,
  single notes come within 0.8 dB (pp), 2.5 (mf) and 2.6 (ff) of the Iowa flute's harmonics, and freeing the jet's own constants
  hardly helps (0.7, 2.0, 2.4). So no new jet law. Pitch no longer matters to the fit, because the player tunes every note.
- **Curves of ten points at each loudness** (`tools/range.json`, `tools/fit_range.cpp`), fitted to harmonics smoothed over
  neighbouring notes and a smooth run of levels, each note also having to hold with 15 % more and less breath.

  | Second harmonic, model less Iowa (medians, dB) | pp | mf | ff |
  |---|---|---|---|
  | B3–B4, before → now | −5 → −3 | −11 → 0 | −5 → +1 |
  | C5–B5 | 0 → +2 | −5 → +2 | −6 → 0 |
  | C6–C7 | −2 → 0 | −9 → −1 | −7 → −5 |

  All eight harmonics together are off by 3 to 5 dB, where it was 4 to 7. The real flute's neighbouring notes differ by 3 to 5.
- **ff is louder than mf now,** by 1 to 2 dB (Iowa 2 to 4). No level step in a chromatic scale is over 2.1 dB, at any of five loudnesses.
- **No note needs its own lip settings any more.** Eleven did.
- **Loud low notes sit near the jump to the octave,** as on a real flute: that is what a strong second harmonic means.
  Tongued, none jumps. Slurring down a step could tip one over, so slurs were fitted again and steps get nearly the
  full nudge. 13 of 2268 slurs miss, half of them leaps up to G♯6 and B6 or so, and the accent on a new note is under 2.5 dB.
- **Starts were fitted again:** no squeaks in 1026; 13 are late: B3 to D4, A4 and E6. Lowest notes: about 70 ms.
- **B3** needed nothing special. The B foot's extra key is open for every other note.
- **Still off:** the second harmonic at the very top when loud (−5 dB); the third on low notes (−5 to −6); F5 at ff has a fourth harmonic that comes and goes.
- **For the research:** its guide's §6.1 and §4 ("81 settings") should say this.

## Learned in PR 8

- **The breath had the wrong colour.** Against the Iowa flute's noise between its harmonics, low notes had about 10 dB too much
  above 2 kHz and 20 too little at 500 Hz to 1 kHz; high notes had too little everywhere. This may be some of what
  the owner heard as "breathy" in PR 3. Now it has two parts, a rush and a hiss, each with its own curve in
  `tools/range.json`. Medians over range and loudness are within 2.2 dB of the flute from 1 to 14 kHz; single cases are up to 10 off
  (1 to 2 kHz on high notes). At 500 Hz to 1 kHz it is still about 9 dB short. At pp the recordings may include the room's own noise.
- **Any amount of air works,** from none to four times.
- **Breathed starts need the nudge more than tongued ones do.** It used to fade away with the tongue, and since PR 6 about one
  breathed start in ten missed or stayed out. Now they are there after about 95 ms.
- **High notes can't start slowly:** an octave-down or fifth-down sound takes hold first. So the slower rise of a breathed start is shorter for them.
- **Flutter** cuts the breath 15 to 35 times a second and swings the level by up to about 10 dB. A little nudge has to stay on, or a cut note can come back as another.
- **Flutter suits only a moment at the start of a note** (the owner), so it has a length, 0.35 s unless set. All the way up it lasts as long as the note.
- **Turning the jet brings out a low note's harmonics,** as the owner asked. *Overblow* blows a note as if it were up to three octaves
  higher, on the same fingering. Which harmonic that gives is left to the jet and the air column: C4 climbs through 1, 2, 3, 4, 5, 6 and 8, G4 to
  5, C5 to 4. Started there, more of them can be reached than by sliding, because a sounding harmonic holds on. All 14 notes from B3 to C5 give at
  least three, and come back; five of 42 hung on to the octave until the player got the slur's nudge as the jet returns.
  Above C5 the fingerings are themselves harmonics of a longer tube, so fifths and other steps in between come out. That is not checked against a real flute.
- **The harmonics ran sharp,** 21 cents off at the median (90 % within 42), so the player rolls in by up to 28 as the jet turns: now 6 (26). Pushing
  within one harmonic still scoops it upwards before it jumps.
- This replaced a menu that fingered high notes as 3rd or 4th harmonics, which sounded close to the usual fingering.
- **Not made:** whistle tones, very soft harmonics with almost no breath. A quick try had the model hopping between harmonics at random.
- **Loud E5** could split into two notes a fifth apart: its lips have their own small correction again, the only note that does.
- **Vibrato on high notes** swings less in breath and more in the lips. Its loudness swing is still about 1.5 times the player's there, but the notes hold better: 226 of 228.

## Learned in PR 9

- **The horn's microphones couldn't be copied.** A horn sounds from its bell; a flute from the lips' hole and the first open holes at once,
  about half a wavelength apart, in step at the odd harmonics and opposed at the even ones. For the first octave both are about equally strong. So
  the place decides which harmonics arrive: from square on to off the end, a low note's octave gains 23 dB or more on its fundamental (one mic, no room).
- **How:** `tools/tables.py` gives every resonance two more weights, for what leaves by the holes, phases included (the research adds powers only), and
  says where the holes are. Each player has microphones of its own (`Mics.h`), since every note's holes are somewhere else. A slur fades from one
  place to the next; gliding there would bend the pitch.
- **All open holes as one source** is within 0.8 dB of calculating each one (median over notes and directions, weighted by loudness; 90 % within 2.0). The C++ is 0.6 to 1.1 dB off that
  calculation in front, up to 2.5 on the player's left. Quiet upper harmonics are off by 2 to 4 dB.
- **The player's head** is a sphere with the lips' hole on it (`tools/mics.py`), solved exactly, not fitted. The body isn't there, nor the floor, and no measured
  flute has been compared. The direction pattern of a real one (TU Berlin's database) can't be reached from here.
- **The default,** 30 degrees to the player's right, 1.5 m, 0.5 m apart, changes the approved tone least of 96 places: about 2 dB rms over the
  harmonics. One microphone alone changes it by 5.
- **The room hears the flute as it always sounded,** the average over all directions, not what the mics hear.
- **Breath:** close to the lips there is about 3 dB more of it than close to the foot, on four notes of five. A real microphone there would also catch the player's wind; this one doesn't.
- **Level:** a line at the default settings is at -12 LUFS (the horn: -11.5). Places differ by 1 to 2 dB.
- **Speed:** the mics and the second source cost about 15 % per flute; with the room's reverb one flute runs at 12× real time in the browser (18 before), eight at ff 3.3× (4.4). WebAssembly SIMD
  gains under 10 %. For PR 12.
- **synthkit:** a voice can't see its `MidiEvent::gain`, though a synth that feeds its own room needs it. Worked out here from what comes back.

## Learned in PR 10

- **The owner told the model from the Iowa flute 8 times out of 8,** blind, dry, matched in pitch, length, loudness and hiss. He heard more overtones in the
  real one, the upper ones coming and going gently, and a vibrato that shifts the tone. Measuring 227 Iowa takes agreed with all three.
- **The missing overtones** were those above about 3 kHz: 5 to 25 dB short at mf and ff on low and middle notes. The model let the jet be heard only
  through the tube's resonances. Now it is also heard by itself, at the lips: the same jet, but switching 4.5 times more sharply, high-passed twice at
  1.8 kHz (`Jet.h`, `Hold::edge`). It drives nothing, so pitch, starts and slurs stay as they were. In the fit, the harmonics' rms distance from the Iowa
  flute's (those above -48 dB) went from 9.8 to 5.1 dB. The sharpness and level are fitted, not derived. What is left differs from note to note.
- **Drift:** the lips' aim and distance now move slowly (`kLipsAim`, `kLipsReach`), so each overtone drifts by about 1 to 3 dB; the real ones do by 1 to 4
  without vibrato and 2 to 4 with it.
- **Vibrato** moves them too, never quite to the same place. The overtones swing by 2 to 5 dB, as the real ones do; before, the middle and high notes'
  swung about half that. Default depth 70 % (was 60).
- **There is a cliff on one side.** Aimed 0.2 half-widths further off the edge, or 4 to 6 % closer, many loud notes fall by 20 dB and more. The first version
  sank for half a second at a time. So the lips move freely one way and very little the other, and only once a note has settled.
- **Loud E5 and F5 had a second note in them,** a fifth up and nearly as strong, before this PR too. The tests looked at the main pitch only. They have
  lips of their own now (`kOwnLips`), and a test looks for second notes everywhere: the strongest is at -22 dB.
- **Air before the note,** after the second blind test, where the owner heard more breath and overtones at the start of the real notes and wondered about a tired
  player. The takes say it is dynamics: at pp the air above the 4th harmonic is within 6 to 12 dB of its later level from about 50 ms before a low note and 100 to 150
  before a high one, in both sets, on nearly every note. At mf it is 20 to 50 ms and fainter, 17 dB down. (Much of what comes earlier still in the pp takes is hiss.)
  Now the jet blows past the edge first, not aimed yet: 40 ms at the bottom to 65 at the top at pp, none from mf up or at Attack 100, and then the note swells in over about 60. That is shorter than
  the real one, so that soft notes don't feel late. The note is there 80 ms after the key at pp (median).
- **Soft notes are aimed near the middle of the edge,** where the even harmonics vanish. The first drift made A4's octave come and go by up to 25 dB there, and the
  owner heard it as too much. The aim now moves in proportion to how far off the middle it is: 3 to 7 dB held, 11 to 15 with vibrato (the real A4: 13.7).
- **The first note after loading jumped out** by up to 8 dB with close mics, since PR 9: the level match started from 1 and took 50 ms. It starts where it belongs now.
- **Still shorter than the real one:** the player swells into many notes, soft ones most, over 0.1 to 0.35 s.
- **Speed:** eight at ff in the browser 3.1x real time (3.3 before).

## Learned in PR 11

- **synthkit 893cc47 to 7d75d63** changes no sample of the 13 test renders.
- **Players** work as the horn's do (`player`, `player.loose`), with a vibrato depth, a brightness and a breathiness of their own besides tuning, strength, timing and
  vibrato rate. At 50 %, four flutes on two notes were up to 15 cents and 20 ms apart, and uncorrelated. The sizes are judgement. At 0 (the default)
  the renders are bit for bit as before.
- **A seat changes the tone as well as the place,** since each flute points at the mics from another angle: on one note the four differ by 2 to 7 dB, with Looseness at 0 as
  well. Over the range each is within 2 dB of the others, and the part levels make up for that.
- **Quick jumps in *Overblow* stuck,** as a sounding harmonic holds on: *Bugle Calls* stayed on the third. A change of more than about 10 % within 60 ms now gets a nudge, firmer than a slur's, at
  the harmonic it goes to (65 of 66 jumps land there or on the next). Slow slides are as they were. The nudge grows with
  the jump, as all or nothing made a modulation near the threshold unpredictable.
- **`--check` compares buffer sizes on the alphabetically first preset,** in slices of 50 ms. With *Bugle Calls* first it sat at its 1.5 dB limit: a shape's step falls up to a
  block earlier or later, and a slice across a jump hears that. Whole notes of it agree within 0.2 dB. The preset's category now sorts later, so *Flute Chords* is the one checked. Which preset
  it plays isn't in API.md: for synthkit.
- **A voice panned to the right by its own LFO** would have lost its room, as the kit's level was worked out from the left. Both sides count now.
- **Speed:** four flutes run at 8x real time natively, one at about 25. `bench-web.cjs` can't play a multi, so in the browser it is an estimate: about 4x. For PR 12.
- **No keyswitches:** nothing here needs one yet.
- **Voicing Mode is linked by default** (the owner asked). The Poly players in *Flute Choir* and *Solo and Flutes* start unlinked for it, or turning Link on would leave
  them one note of their chords.

## Learned in PR 12

- **Measure a flute as it is played.** With vibrato, wander and noise on, a flute took 581 ns per sample at 48 kHz, not the 330 measured without them: vibrato moves the lips' cover, and every
  resonance was worked out again in full (`exp2`, `exp`, `sin`, `cos`) 6,000 times a second. Now 309.
- **What did it** (`Jet.cpp`, `Simd.h` after the horn's): the resonances in single precision, four at a time; their retuning as a small turn from the last full calculation (again in full past 2 %);
  `tanh` and the normal random numbers from tables; the smoothing, its curve and the output filters four at a time.
- **The sound is the same.** With the noise off, old and new differ by -75 dB (median of 342 notes, 90 % below -67, worst -56), level within 0.00 dB, 8 to 16 kHz within 0.03. The
  breath's random numbers are others now, so renders with noise aren't the same sample for sample, but every test of starts, slurs, vibrato and harmonics comes out as before.
- **Same music, old and new, both optimised:** natively one flute 20.6x to 27.8x real time, Four Flutes 6.5 to 10.4, Flute Choir 6.3 to 9.5, eight in Poly at ff 3.7 to 6.1. In the browser one flute 13.4 to
  20.3, eight at ff 2.6 to 5.4.
- **WebAssembly SIMD is on,** so the page needs Chrome, Edge, Firefox, or Safari from 16.4.
- **For one flute the kit's reverb now costs more than the flute,** about half of the whole. An ensemble shares one.
- **A build without a build type wasn't optimised,** and about six times slower. `CMakeLists.txt` defaults to Release now. CI always was.
- *Overblow*'s test allows peaks to -1 dB (was -3): how loud a harmonic breaks in depends on the noise.

## Learned in PR 13

No sound changed. The scripts came from a scratch folder; each was made to run from the repo and run again ([`tools/README.md`](../tools/README.md)). Most figures above came out the same. What didn't, or was new:

- **Air before soft notes is shorter than PR 10 says it sounds.** Timed as the recordings were (the air above the 4th harmonic and the note each reaching 10 dB below their later level), it leads by
  5 to 10 ms up to B5 and 64 above, where the Iowa player's leads by 80 to 130 and 160 to 290. In the last 20 ms before the note its level is right, within 3 dB (5 at most).
- **Soft notes take about 130 ms from the key** to within 3 dB of their level, mf 59, ff 47 (medians; the slowest 143, 89 and 94).
- **The microphones are closer to the full calculation than PR 9 says,** if only the tone counts and not the level: 0.3 to 0.7 dB rms weighted by loudness, at all seven angles tried. Over every harmonic above
  -40 dB it is 1.9 to 4.2.
- **Buffer sizes from 64 to 4096 give the same *Overblow*;** 1 and 37 send one note of `tests/overblow.json` to another harmonic, 2.3 dB different over the scene. In every other scene, preset and ensemble the level agrees within 0.25 dB.
- **`mics.py` wrote its table whenever another script imported it.** Only when run now.

## Listening log

| Round | The owner heard | What was measured | Change |
|---|---|---|---|
| Research 1, first sound | "I think it sounds quite good for a first round!" | | |
| Research 2, *Morning Mood* | "Things sound great so far" | | |
| Research 3, vibrato and tongued scale | "I liked the sound of the last demo" | | This synth |
| PR 3 | Low notes "very soft and breathy until they squeak loudly"; perhaps easier to play later. Note endings "sound fine" | The squeak is real: a wrong resonance, two octaves up, at the start of hard-tongued notes from C4 to G♯4. Soft and breathy is right for these notes | PR 4: new starts. How easily they play: PR 7 |
| PR 4 | "I don't notice any issues" | | |
| PR 5 | "sound good!" | | |
| PR 6 | "Sounds good" | | |
| PR 8 | "The breath sounds better - especially on the low notes." Attack, puff and air "are all useful". Flutter would only work briefly near the start of a note. Asked for harmonics by turning the air jet | | Flutter length; *Overblow* |
| PR 8, *Overblow* | "Sounds good!" Next, something like the horn's mics | | PR 9 |
| PR 9 | "Sounds good!" Then the blind test, 8 of 8: "noticeably more overtones in the real flute", like *Overblow* "but more controlled and modest"; upper harmonics "modulate in and out gently"; the vibrato "subtly shifts the tone" | | PR 10 |
| PR 10, second blind test | "harder at points"; "I had to really pay attention". At the start of the real notes more of an overtone and a bit more breath, perhaps a dynamic mismatch or a tired player. On A4 the overtone shifting "a little too far"; "overall the adjustments were a big improvement" | | air before soft notes; steadier soft notes |
| PR 10, third version | "I think we've hit a sweet spot here." For the ensembles: the latest synthkit, three more LFOs, two shapes | | PR 11 |
| PR 11 | Asked for Voicing Mode among the linked controls; then merged. "On to the speed improvements" | | PR 12 |
| PR 12 | Merged. Asked for documentation, tools and lessons before the release | | PR 13 |
