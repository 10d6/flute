"""
Compares builds of this synth with each other, and measures one. tools/README.md says how to build an older version to compare with.

  python3 tools/builds.py null OLD [NEW] [name=value ...]   every scenario in tests/: the same, or how far apart. After a change to the breath's random
                                                              numbers use air=0 wander=0 (not applied to multis)
  python3 tools/builds.py speed BUILD ...                   times real time: one flute, the ensembles, eight loud players
  python3 tools/builds.py response BUILD ...                ms from key to sound, by dynamics and by how hard the key is hit
  python3 tools/builds.py level BUILD ...                   loudness (LUFS) of a line on every sound in the menu, and what the limiter did
  python3 tools/builds.py players BUILD ...                 Four Flutes, one player at a time: tuning, timing and level of each
  python3 tools/builds.py jumps BUILD ...                   quick steps of Overblow: which harmonic each one lands on
  python3 tools/builds.py blocks BUILD ...                  does the host's buffer size change the sound? Every scenario, preset and ensemble at four sizes

BUILD and NEW default to build/flute_render. Needs numpy, scipy, soundfile; `null` and `level` also need ../instrument-research (for its
loudness meter), or RESEARCH=path.
"""
import glob, json, os, subprocess, sys, tempfile, time
from concurrent.futures import ThreadPoolExecutor
import numpy as np
import recordings as R

SR = R.SR; HERE = R.HERE; db = R.db; hz = R.hz
LINE = ((67, .5), (71, .5), (74, .5), (79, 1), (77, .25), (76, .25), (74, .5), (72, .5), (71, 1)); CHORDS = ((67, 71, 74, 79), (65, 69, 74, 77), (64, 67, 72, 76), (62, 67, 71, 74))


def meter():
    sys.path.insert(0, os.path.join(os.environ.get("RESEARCH", os.path.join(R.ROOT, "..", "instrument-research")), "tools", "evaluation", "blind_test")); import blind_test; return blind_test.lufs


def every(f, jobs):
    with ThreadPoolExecutor(os.cpu_count()) as p: return list(p.map(f, jobs))


def line(notes, vel=80, up=0, slur=.03):
    """Key presses for (note or notes, seconds) one after another; slur: seconds a key is held past the next (below 0: let go before it)."""
    t = 0; e = []
    for n, d in notes:
        for k in np.atleast_1d(n): e += [{"t": round(t, 3), "on": int(k) + up, "vel": vel}, {"t": round(t + d + slur, 3), "off": int(k) + up}]
        t += d
    return sorted(e, key=lambda q: q["t"])


def chords(n=4, up=0): return line([(CHORDS[i % 4], 1.2) for i in range(n)], up=up, slur=-.05)
def multi(name): return json.load(open(os.path.join(R.ROOT, "multis", name + ".json")))


def sounds():
    """Every sound in the menu, with something that suits it: (name, patch= or multi=, events)."""
    for f in sorted(glob.glob(os.path.join(R.ROOT, "presets", "**", "*.json"), recursive=True)):
        n = os.path.relpath(f, os.path.join(R.ROOT, "presets"))[:-5]; yield n, {"patch": n}, chords() if n.startswith("Players") else ([{"t": 0, "cc": 2, "value": 70}] if "breath-c" in n else []) + line(LINE)
    for f in sorted(glob.glob(os.path.join(R.ROOT, "multis", "*.json"))):
        n = os.path.basename(f)[:-5]; yield n, {"multi": n}, line(LINE, up=5) if n == "flutes-in-octaves" else line(LINE) if n == "four-flutes" else chords()


def play(build, scenario, *more):
    """Any scenario, as (samples, rate, what flute_render said)."""
    import soundfile as sf
    if isinstance(scenario.get("multi"), str): scenario = {**scenario, "multi": multi(scenario["multi"])}      # a name only works for files in tests/
    with tempfile.TemporaryDirectory() as d:
        j, w = os.path.join(d, "a.json"), os.path.join(d, "a.wav")
        with open(j, "w") as f: json.dump(scenario, f)
        r = subprocess.run([build, j, "--out", w, *more], capture_output=True, text=True, cwd=R.ROOT)
        if r.returncode: raise SystemExit(r.stdout + r.stderr)
        x, rate = sf.read(w, always_2d=True); return x, rate, r.stdout.splitlines()[0]


def scenarios(params={}):
    for f in sorted(glob.glob(os.path.join(R.ROOT, "tests", "*.json"))):
        s = json.load(open(f)); s.pop("expect", None); yield os.path.basename(f)[:-5], s if "multi" in s or not params else {**s, "params": {**s.get("params", {}), **params}}


def null(builds, params):
    if not builds: raise SystemExit(__doc__)
    old, new = (builds + [HERE])[:2]; lufs = meter(); worst = -999
    for name, s in scenarios(params):
        (a, rate, _), (b, _, _) = (play(k, s) for k in (old, new)); loud = [lufs(v.mean(1), rate) for v in (a, b)]
        if a.shape != b.shape: far = "different lengths"; worst = 0
        elif (a == b).all(): far = "the same"
        else: q = db(np.std(a - b) / (np.std(a) + 1e-20)); worst = max(worst, q); far = "%.0f dB apart" % q
        print("%-20s %-18s peak %6.1f > %6.1f dBFS   loudness %6.1f > %6.1f LUFS" % (name, far, db(np.abs(a).max()), db(np.abs(b).max()), *loud))
    print("all the same" if worst == -999 else "furthest apart: %.0f dB" % worst)


def speed(builds, params):
    """A long clip less a short one, so that starting up doesn't count; the best of three."""
    bars = lambda keys: line([([k + i % 3 for k in keys], 1.2) for i in range(20)], 90, slur=.02 if len(keys) == 1 else -.05)
    J = [("one flute", {"patch": "init", "params": params}, (67,))] + [(n, {"multi": n}, k) for n, k in (("two-flutes", (67,)), ("four-flutes", (67,)), ("flute-choir", (62, 67, 71, 74)), ("solo-and-flutes", (60, 64, 67, 79)))] + [("eight in Poly at ff", {"patch": "init", "params": {**params, "voiceMode": 2, "dynamics": 100}}, (60, 64, 67, 72, 76, 79, 84, 88))]
    for name, s, keys in J:
        out = []
        for b in builds:
            took = []
            for L in (4, 24):
                best = 1e9
                for _ in range(3): t = time.time(); play(b, {**s, "length": L, "events": [e for e in bars(keys) if e["t"] < L - .5]}); best = min(best, time.time() - t)
                took.append(best)
            out.append("%5.1f" % (20 / (took[1] - took[0])))
        print("%-20s %s times real time" % (name, " > ".join(out)))


def response(builds, params):
    def one(j):
        b, m, p, vel = j; x = R.render(b, [{"t": .1, "on": m, "vel": vel}, {"t": 1.6, "off": m}], {**R.DRY, **p, **params}, 1.7)[:, 0]; e = R.level(R.band(x, .7 * hz(m), 2.5 * hz(m)), .012); top = np.median(e[int(.9 * SR):int(1.4 * SR)]); return [(np.argmax(e > top * 10 ** (d / 20)) / SR - .1) * 1000 for d in (-10, -3)]
    for what, p, vel in [("dynamics %3d" % d, {"dynamics": d, "dynamics.vel": 0}, 80) for d in (0, 25, 50, 100)] + [("velocity %3d" % v, {}, v) for v in (30, 64, 90, 120)]:
        print("%s, B3 to B6: " % what + " | ".join("to -10 dB %3.0f ms, to -3 dB %3.0f (slowest %3.0f)" % (*np.median(v, 0), v[:, 1].max()) for v in (np.array(every(one, [(b, m, p, vel) for m in range(59, 97, 3)])) for b in builds)))


def level(builds, params):
    lufs = meter()
    for name, what, events in sounds():
        out = []
        for b in builds: x, rate, said = play(b, {**what, "length": 6.5, "params": params, "events": events}); out.append("%5.1f LUFS, %s" % (lufs(x.mean(1), rate) , said.split(": ", 1)[-1]))
        print("%-36s %s" % (name, " | ".join(out)))


def player(b, n, loose, i, sample=0):
    """One of the four players alone, dry."""
    m = multi("four-flutes"); m["bus"]["on"] = False
    for j, p in enumerate(m["parts"]): p["mute"] = j != i; p.setdefault("params", {})["player.loose"] = loose
    x, rate, _ = play(b, {"multi": m, "sampleRate": SR, "length": 1.9, "events": [{"t": .1, "on": n, "vel": 80}, {"t": 1.7, "off": n}]}); return x


def players(builds, params):
    for k, b in enumerate(builds):
        for loose in (0, 50, 100):
            X = every(lambda j: player(b, *j), [(n, loose, i) for n in range(62, 94, 4) for i in range(4)]); V = []
            for q, x in enumerate(X):
                n = range(62, 94, 4)[q // 4]; y = x.mean(1); e = R.level(y, .005); top = np.median(e[int(.6 * SR):int(1.5 * SR)]); s = x[int(.6 * SR):int(1.5 * SR)]; V.append((1200 * np.log2(R.pitch(y[int(.1 * SR):int(1.7 * SR)], n) / hz(n)), (np.argmax(e > .3 * top) / SR - .1) * 1000, 10 * np.log10(np.mean(s ** 2))))
            V = np.array(V).reshape(-1, 4, 3); V[:, :, 2] -= V[:, :, 2].mean(1, keepdims=True); m = np.median(V, 0); w = np.median(np.ptp(V, 1), 0)
            print("build %d, Looseness %3d: on one note the four are %4.1f cents, %3.0f ms and %3.1f dB apart (median) | each: " % (k + 1, loose, *w) + "; ".join("%+.0f ct %3.0f ms %+.1f dB" % tuple(q) for q in m))


def jumps(builds, params):
    """The lowest harmonic within 14 dB of the strongest, a moment after each step of Bugle Calls' own shape."""
    P = json.load(open(os.path.join(R.ROOT, "presets", "Rhythm and Motion", "bugle-calls.json"))); print("asked for", [round(2 ** (3 * p[1]), 1) for p in P["shapes"][0]["curves"][0]["points"][::2]], "(1 to 8; only what a note can do comes)")
    for k, b in enumerate(builds):
        for m in (59, 60, 62, 64, 65, 67, 69):
            x = play(b, {"patch": P, "sampleRate": SR, "length": 4.6, "events": [{"t": 0, "on": m, "vel": 80}, {"t": 4.3, "off": m}]})[0].mean(1); got = []
            for i in range(16):
                s = x[int((i * .25 + .1) * SR):][:SR // 8]; S = np.abs(np.fft.rfft(s * np.hanning(len(s)), 1 << 16)); f = np.arange(len(S)) * SR / (1 << 16); h = np.array([S[(f > .97 * j * hz(m)) & (f < 1.04 * j * hz(m))].max() for j in range(1, 10)]); got.append(1 + int(np.argmax(h > h.max() * .2)))
            print("build %d, note %d" % (k + 1, m), got)


def blocks(builds, params):
    L = list(scenarios()) + [(n, {**w, "length": 3, "events": line([(72, 1), (76, 1.4)])}) for n, w, _ in sounds()]
    for k, b in enumerate(builds):
        worst = 0
        for name, s in L:
            X = [play(b, s, "--block", str(n))[0] for n in (512, 1, 37, 4096)]; apart = max(db(np.abs(x - X[0]).max()) for x in X[1:]); v = [10 * np.log10(np.mean(x ** 2) + 1e-12) for x in X]; worst = max(worst, np.ptp(v))
            if apart > -100: print("build %d, %-36s level within %.2f dB, samples up to %.0f dBFS apart" % (k + 1, name, np.ptp(v), apart))
        print("build %d: %d sounds, the worst %.2f dB in level; any not listed are the same to -100 dBFS" % (k + 1, len(L), worst))


if __name__ == "__main__":
    do = dict(null=null, speed=speed, response=response, level=level, players=players, jumps=jumps, blocks=blocks); a = sys.argv[1:]
    if not a or a[0] not in do: raise SystemExit(__doc__)
    b = [os.path.abspath(q) for q in a[1:] if "=" not in q]; do[a[0]](b or ([] if a[0] == "null" else [HERE]), {k: float(v) for k, v in (q.split("=", 1) for q in a[1:] if "=" in q)})
