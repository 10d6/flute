"""
Makes things to listen to.

  python3 tools/listen.py real ../instrument-research OUT.html "NAME" [note ...]        a blind test: the Iowa flute or the synth? Notes as dynamic:midi:v or n
                                                                                          (with vibrato or not), such as pp:69:v mf:62:n. Without any, 12 at random
                                                                                          that no test has used yet
  python3 tools/listen.py versions ../instrument-research OUT.html "QUESTION" label=BUILD ...   a blind test: two to four builds play five phrases. Best and worst?
  python3 tools/listen.py demo OUT.wav [sound ...]                                      one recording of the named presets and ensembles (all of them, if none), with the
                                                                                          time each starts: to send with a PR. Names as in presets/ and multis/

The page maker is tools/evaluation/blind_test in instrument-research; its check.cjs clicks through a finished page. A `real` page has Iowa's recordings
inside, which have no formal licence: send it to the listener, but never commit or publish it. BUILD is a flute_render; `real` and `demo` use
build/flute_render. Needs numpy, scipy, soundfile.

Notes used so far are in USED: use others, as the listener has heard those, and add yours. Results go in the listening log in docs/PLAN.md.
"""
import csv, os, random, sys
import numpy as np
import recordings as R
from builds import line, play, sounds

SR = R.SR; LOUD = {"pp": "soft", "mf": "medium loud", "ff": "loud"}; NAMES = "C D♭ D E♭ E F G♭ G A♭ A B♭ B".split(); name = lambda m: NAMES[m % 12] + str(m // 12 - 1)
USED = {"pp": [61, 64, 69, 75, 79, 84], "mf": [60, 66, 74, 83, 88], "ff": [67, 72, 79, 90, 93]}


def pair(research, note):
    """The recording and the synth, in step: same pitch, vibrato rate, start and length."""
    kind, dyn, m, x = note; a, b = R.sounding(x); lead = int(.35 * SR); cut = lambda z, i: np.pad(z, (lead, lead))[i:][:b - a + lead + int(.12 * SR)]; real = cut(x, a); f = R.pitch(x[a:b], m); p = {}
    if kind == "vib":
        with open(os.path.join(research, "data/woodwind_measurements/flute_iowa_vibrato.csv")) as q: p = {"vibrato.rate": float(np.clip(float(r["rate_hz"]), 3, 8)) for r in csv.DictReader(q) if (r["vibrato"], r["dynamic"], int(r["midi"])) == ("1", dyn, m)}
    hold = (b - a) / SR; bend = 0; best = None
    for _ in range(6):      # its pitch and length both drift a little by chance: try until they fit
        y = R.synth(R.HERE, note, {**p, "sk.pitch": float(np.clip(bend, -12, 12))}, hold, .5, .6); c, d = R.sounding(y); z = cut(y, c); z = np.pad(z, (0, max(len(real) - len(z), 0)))[:len(real)]; miss = 12 * np.log2(f / R.pitch(y[c:d], m)); bad = abs(miss) + abs((b - a) - (d - c)) / SR
        if best is None or bad < best[0]: best = (bad, z, miss)
        hold += float(np.clip(((b - a) - (d - c)) / SR, -.3, .3)); bend += .7 * miss
    print("%s %-4s %-6s %.1f s, pitch matched within %.0f cents" % (dyn, name(m), kind, len(real) / SR, abs(100 * best[2]) + .5)); return real, best[1]


PHRASES = [("Separate notes, medium loud", line([(67, .7), (71, .7), (74, .7), (72, .7), (69, .7), (67, 1.3)], 75, slur=-.1)), ("A slurred tune", line([(74, .5), (79, .5), (83, .5), (86, 1), (84, .25), (83, .25), (81, .5), (79, 1.5)], 80)),
           ("Soft and low", line([(60, 1), (64, 1), (62, .7), (59, .7), (60, 1.6)], 30)), ("Loud and high", line([(86, .4), (88, .4), (91, .8), (90, .4), (88, .4), (86, 1.5)], 118)), ("Fast notes", line([(k, .13) for k in (72, 74, 76, 77, 79, 77, 76, 74, 72, 74, 76, 77)] + [(79, 1.2)], 90, slur=-.03))]


def demo(out, want):
    import soundfile as sf
    L = list(sounds()); S = {n: (w, e) for n, w, e in L}; clips = []; t = 0
    for n in want or S:
        if n not in S: raise SystemExit("no %s; there are: %s" % (n, ", ".join(S)))
        w, e = S[n]; x, rate, _ = play(R.HERE, {**w, "sampleRate": 48000, "length": 6.8, "events": e}); x[-4800:] *= np.linspace(1, 0, 4800)[:, None]; print("%d:%02d %s" % (t // 60, t % 60, n)); clips.append(x); t += len(x) / rate
    x = np.vstack(clips); sf.write(out, x / max(1, np.abs(x).max() / .9), 48000, subtype="PCM_16")


def main():
    a = sys.argv[1:]
    if a[:1] == ["demo"] and len(a) > 1: return demo(a[1], a[2:])
    if len(a) < 4 or a[0] not in ("real", "versions"): raise SystemExit(__doc__)
    sys.path.insert(0, os.path.join(a[1], "tools", "evaluation", "blind_test")); import blind_test as B
    if a[0] == "versions":
        builds = {k: os.path.abspath(v) for k, v in (q.rsplit("=", 1) for q in a[4:])}; sound = lambda b, e: play(b, {"patch": "init", "sampleRate": SR, "length": e[-1]["t"] + 1.2, "events": e})[0].mean(1)
        B.versions(a[2], a[3], a[3], {k: k for k in builds}, [(n, dict(zip(builds, B.match([sound(b, e) for b in builds.values()], SR, -20))), SR) for n, e in PHRASES]); return
    notes = {(n[1], n[2], n[0][0]): n for n in R.recorded(a[1])}; want = [(d, int(m), v) for d, m, v in (q.split(":") for q in a[4:])]
    if not want: want = [q for d in LOUD for q in random.sample([k for k in notes if k[0] == d and k[1] not in USED[d]], 4)]; print("notes:", " ".join("%s:%d:%s" % q for q in want), "(add them to USED)")
    T = []
    for q in want:
        if q not in notes: raise SystemExit("Iowa has no %s:%d:%s" % q)
        if q[1] in USED[q[0]]: print("%s:%d has been used before" % q[:2])
        T.append((name(q[1]) + ", " + LOUD[q[0]], *B.match(pair(a[1], notes[q]), SR), SR))
    B.pairs(a[2], a[3], "flute", T)


if __name__ == "__main__": main()
