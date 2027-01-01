# Tools

What each script answers, and what it needs. *Research* is a checkout of 10d6/instrument-research (private) beside this repo, as
`../instrument-research`; the recordings are in it. *Build* is `cmake -S . -B build -G Ninja && cmake --build build`. The Python ones need
`pip install numpy scipy soundfile` (and `numba` where the research model runs).

## Does it still sound right?

| Question | Command | Needs |
|---|---|---|
| Do notes speak, slur, stay in tune and end? | `ctest --test-dir build -R '^flute_' -E '_check$' --output-on-failure` (4 minutes) | build |
| Did this change alter the sound at all? | `python3 tools/builds.py null OLD` | build, research |
| The same, if the breath's random numbers changed | `python3 tools/builds.py null OLD air=0 wander=0` | build, research |
| How soon does a note speak after the key? | `python3 tools/builds.py response [OLD build/flute_render]` | build |
| How loud is every preset and ensemble? | `python3 tools/builds.py level` | build, research |
| How far apart are the players of an ensemble? | `python3 tools/builds.py players` | build |
| Do quick jumps of *Overblow* land? | `python3 tools/builds.py jumps` | build |
| Does the host's buffer size change anything? | `python3 tools/builds.py blocks` | build |
| Does any note go on for ever? | `python3 synthkit/tools/stress.py build/flute_render 300 room.on=0` | build |
| Do the ensembles play on the page, linked too? | `NODE_PATH=$(npm root -g) node tools/ensembles.cjs` | the browser page, Playwright |

`OLD` is a `flute_render` built from another commit. Make one before a change, and keep it (`Release` matters: older commits don't set it, and then
run about six times slower):

```
git worktree add /tmp/old main && git -C /tmp/old submodule update --init
cmake -S /tmp/old -B /tmp/old/build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build /tmp/old/build --target flute_render
```

## Is it like the real flute?

| Question | Command | Needs |
|---|---|---|
| A held note's harmonics, their drift and swing, vibrato, breath | `python3 tools/recordings.py ../instrument-research held [OLD build/flute_render]` | build, research |
| Does it start the same way? | `python3 tools/recordings.py ../instrument-research starts …` | build, research |
| Does it end the same way? | `python3 tools/recordings.py ../instrument-research ends …` | build, research |
| How long does a player's air sound before a note? | `python3 tools/recordings.py ../instrument-research before` | research |
| Do the microphones hear what a full calculation says? | `python3 tools/check_mics.py ../instrument-research` | build, research |
| Can the owner tell it from the real flute? | `python3 tools/listen.py real ../instrument-research OUT.html "Flute test 3"` | build, research |
| Which build do they like best? | `python3 tools/listen.py versions ../instrument-research OUT.html "Which is best?" before=OLD now=build/flute_render` | builds, research |
| Something to send with a PR | `python3 tools/listen.py demo OUT.wav four-flutes "Rhythm and Motion/bugle-calls"` | build |

**A `real` page has Iowa's recordings inside.** Send it to the listener, but never commit or publish it.
Any setting can be tried without a build: `… held wander=0 overtones=150`.

## Is it fast enough?

| Question | Command | Needs |
|---|---|---|
| Old and new, one flute to eight | `python3 tools/builds.py speed OLD build/flute_render` | builds |
| The model alone, per sample | `build/probe speed` (`probe.cpp` says how to build it) | |
| The browser | `node synthkit/web/test/bench-web.cjs build-web/web/flute.html tests/section.json` (it can't play a multi) | the browser page |

## Making the tables

| Script | Writes | Run it after changing |
|---|---|---|
| `tables.py` | `src/model/Tables.h`, `tests/reference/` | the research model, or `range.json`, `STARTS` or `VIBRATO`. `--check` compares instead |
| `mics.py` | `src/model/HeadDirections.h` | the player's head |
| `fit_range.cpp` | prints rows for `range.json` | the jet or the air columns |
| `fit_starts.cpp` | prints rows for `STARTS` in `tables.py` | the jet, the air columns or `range.json` |
| `fit_lips.cpp` | prints a row for `kOwnLips` in `Player.h` | the same, if the test `alone` finds a second note in a loud one |
| `probe.cpp edge` | nothing: how far each note is from falling silent | the same, before changing how far the lips drift (`kLips…`, `kMostAim` in `Player.h`) |

`range.json` holds how notes are held. `play.cpp` (`build/flute_play`) plays the model alone.

**Fitted once, script not kept,** since each needed a changed copy of the model:
- The jet's own sound at the edge (`kEdgeSharpness`, `kEdgeHz`, `Hold::edge`): the jet's push recorded at six sharpnesses, then level, corner and order by least squares to
  227 notes' harmonics above -48 dB.
- The breath's two curves (`rush` and `hiss` in `range.json`): each alone, then the mix that fits five bands of noise best, by range and loudness.
- Vibrato's recipe (`VIBRATO` in `tables.py`): 80 combinations of pressure, width and cover on nine notes, by pitch, level and harmonic swing.

To judge a new fit of any of them: `recordings.py … held`.
