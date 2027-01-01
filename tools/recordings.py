"""
Measures the University of Iowa flute and builds of this synth in the same way: every recorded note (B3 to C7, with and without vibrato)
against the same note played by flute_render at its loudness, with the mics and the room off. Medians by range and loudness.

  python3 tools/recordings.py ../instrument-research held   [BUILD ...] [name=value ...]    while a note is held: each harmonic's level, how far it drifts
                                                              and swings, the pitch, and the breath between the harmonics
  python3 tools/recordings.py ../instrument-research starts [BUILD ...] [name=value ...]    how long the air is heard before the note, how fast the note swells in
  python3 tools/recordings.py ../instrument-research ends   [BUILD ...] [name=value ...]    how notes fade: times, and how far the pitch sags
  python3 tools/recordings.py ../instrument-research before                                 the recordings alone: the air before a note

BUILD is a flute_render (default build/flute_render). Give an older one as well to see what a change did. name=value sets a parameter.
Needs numpy, scipy, soundfile. About half a minute for each build.

The starts are lined up where each note arrives, so a late one looks fine: tools/builds.py response times them from the key.
"""
import contextlib, io, json, os, subprocess, sys, tempfile, warnings
from concurrent.futures import ThreadPoolExecutor
import numpy as np
from scipy.signal import butter, hilbert, sosfiltfilt

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); SR = 44100; HERE = os.path.join(ROOT, "build", "flute_render")
DYNAMICS = {"pp": 0, "mf": 50, "ff": 100}; RANGES = ((59, 71), (72, 83), (84, 96)); DRY = {"mic.on": 0, "room.on": 0}
AIR = ((500, 1000), (1000, 2000), (2000, 4000), (4000, 8000), (8000, 14000)); HARMONICS = 16
db = lambda v: 20 * np.log10(np.abs(v) + 1e-12); hz = lambda m: 440 * 2 ** ((m - 69) / 12)
band = lambda x, a, b: sosfiltfilt(butter(3, [a, min(b, .45 * SR)], "band", fs=SR, output="sos"), x)


def level(x, seconds):
    n = max(int(seconds * SR), 1); return np.sqrt(np.convolve(x ** 2, np.ones(n) / n, "same") + 1e-16)


def recorded(research):
    """Every recorded note: (vibrato or not, dynamic, midi, samples). Each has up to 0.3 s of what came before it."""
    sys.path.insert(0, os.path.join(research, "tools", "analysis")); import flute_iowa
    out = []
    for kind in ("nonvib", "vib"):
        with contextlib.redirect_stdout(io.StringIO()): notes = flute_iowa.load(os.path.join(research, "audio", "iowa_mis", "flute", kind))
        for (dyn, _), m, x, rate in notes:
            assert rate == SR
            if m <= RANGES[-1][1]: out.append((kind, dyn, m, x))
    return out


def render(build, events, params, length, **more):
    """One performance through flute_render: both channels. more: patch= or multi=."""
    import soundfile as sf
    with tempfile.TemporaryDirectory() as d:
        j, w = os.path.join(d, "a.json"), os.path.join(d, "a.wav")
        with open(j, "w") as f: json.dump({**({} if "multi" in more else {"patch": "init"}), **more, "params": params, "sampleRate": SR, "length": length, "events": events}, f)
        r = subprocess.run([build, j, "--out", w], capture_output=True, text=True, cwd=ROOT)
        if r.returncode: raise SystemExit(r.stdout + r.stderr)
        x, _ = sf.read(w, always_2d=True)
    return x


def synth(build, note, params={}, seconds=2.6, before=.3, after=.05):
    """The same note as a recorded one."""
    kind, dyn, m = note[:3]; p = {**DRY, "dynamics": DYNAMICS[dyn], "dynamics.vel": 0, **({"vibrato.depth": 0} if kind == "nonvib" else {}), **params}
    return render(build, [{"t": before, "on": m, "vel": 80}, {"t": before + seconds, "off": m}], p, before + seconds + after)[:, 0]


def sounding(x):
    """Where the note is within 10 dB of its level."""
    e = level(x, .02); on = np.flatnonzero(e > .316 * np.median(e[int(.4 * len(x)):int(.7 * len(x))])); return on[0], on[-1]


def pitch(x, m):
    """Hz, from the first three harmonics over the middle of the note."""
    c = x[len(x) // 3:][:int(.6 * SR)]; S = np.abs(np.fft.rfft(c * np.hanning(len(c)), 1 << 19)); w = SR / (1 << 19); q = hz(m) * 2 ** (np.arange(-80, 80.5, 1) / 1200)
    return q[np.argmax([sum(S[int(round(k * v / w))] for k in (1, 2, 3)) for v in q])]


def held(x, m):
    """Per harmonic: level (dB, the strongest 0), slow drift (dB, standard deviation below about 5 Hz with the vibrato taken out), vibrato's swing (dB, half
    of it), whole travel (dB, 5th to 95th percentile). Then the vibrato in cents, and the breath in each band against the whole note, dB."""
    a, b = sounding(x); x = x[a:b]; f0 = pitch(x, m); n = int(max(.06, 8 / f0) * SR); w = np.hanning(n); hop = int(.01 * SR); N = 1 << int(np.ceil(np.log2(4 * n))); bin = SR / N; H, P = [], []
    for i in range(int(.3 * len(x)), int(.88 * len(x)) - n, hop):
        S = np.abs(np.fft.rfft(x[i:i + n] * w, N)) / w.sum() * 2; lo = int(.93 * f0 / bin); k = lo + np.argmax(S[lo:int(1.07 * f0 / bin) + 2]); y = np.log(S[k - 1:k + 2] + 1e-12); f = (k + .5 * (y[0] - y[2]) / (y[0] - 2 * y[1] + y[2])) * bin
        P.append(1200 * np.log2(f / f0)); H.append([db(S[int(round(h * f / bin)) - 3:int(round(h * f / bin)) + 4].max()) if h * f < 12000 else np.nan for h in range(1, HARMONICS + 1)])
    H, P = np.array(H), np.array(P); t = np.arange(len(P)) * hop / SR; line = np.c_[np.ones_like(t), t]; wave = lambda r, ks: np.hstack([np.c_[np.cos(2 * np.pi * k * r * t), np.sin(2 * np.pi * k * r * t)] for k in ks])
    solve = lambda A, y: np.linalg.lstsq(A, y, rcond=None)[0]; rate = max(np.arange(3.2, 7, .1), key=lambda r: np.hypot(*solve(np.c_[line, wave(r, (1,))], P)[2:])); A = np.c_[line, wave(rate, (1, 2))]
    ok = ~np.isnan(H).any(0); drift, swing, travel = (np.full(HARMONICS, np.nan) for _ in range(3)); c = solve(A, H[:, ok]); swing[ok] = np.hypot(c[2], c[3]); drift[ok] = [np.convolve(r, np.ones(9) / 9, "valid").std() for r in (H[:, ok] - A @ c).T]
    travel[ok] = np.percentile(H[:, ok], 95, 0) - np.percentile(H[:, ok], 5, 0); tone = 10 * np.log10(np.mean(10 ** (H / 10), 0))
    s = x[len(x) // 3:2 * len(x) // 3][:SR]; S = np.abs(np.fft.rfft(s * np.hanning(len(s)))) ** 2; f = np.fft.rfftfreq(len(s), 1 / SR); off = np.abs(f / f0 - np.round(f / f0)) * f0; air = []
    for lo, hi in AIR: g = (f >= lo) & (f < hi) & (off > min(.3 * f0, 120)); air.append(10 * np.log10(np.median(S[g]) * ((f >= lo) & (f < hi)).sum() / S.sum() / .69) if g.any() else np.nan)      # a median: the harmonics' skirts don't count
    return dict(tone=tone - np.nanmax(tone), drift=drift, swing=swing, travel=travel, cents=np.hypot(*solve(A, P)[2:4]), air=np.array(air))


def start(x, m):
    """ms by which the air above the 4th harmonic comes before the note itself, each at 10 dB below its later level; ms the note takes from -20 to -3 dB;
    the air's level in the 20 ms before the note arrives, dB against later."""
    f0 = pitch(x, m); n = len(x); s = slice(int(.5 * n), int(.72 * n)); own, air = level(band(x, .7 * f0, 2.5 * f0), .012), level(band(x, max(3.5 * f0, 1500), 9000), .012); A, B = np.median(own[s]), np.median(air[s])
    when = lambda e, top, d: np.argmax(e > top * 10 ** (d / 20)) / SR * 1000; i = int(when(own, A, -10) * SR / 1000)
    return when(own, A, -10) - when(air, B, -10), when(own, A, -3) - when(own, A, -20), db(air[max(i - int(.02 * SR), 0):i + 1].max() / B)


def end(x, m):
    """ms from -3 to -20 dB at the end, and cents the pitch has moved by when 12 dB down."""
    e = level(x, .008); top = np.median(e[int(.45 * len(x)):int(.7 * len(x))]); k = np.flatnonzero(e > .5 * top)[-1]; near = np.median(e[max(k - int(.25 * SR), 0):max(k - int(.1 * SR), 1)]); last = lambda d: np.flatnonzero(e > near * 10 ** (d / 20))[-1]; a = last(-3)
    f = np.gradient(np.unwrap(np.angle(hilbert(band(x, .8 * hz(m), 1.25 * hz(m)))))) * SR / 2 / np.pi; w = int(.02 * SR); f = np.convolve(f, np.ones(w) / w, "same")
    return (last(-20) - a) / SR * 1000, 1200 * np.log2(max(f[last(-12)], 1) / np.median(f[max(a - int(.25 * SR), 0):a - int(.05 * SR)]))


def groups(notes, kinds=("nonvib", "vib")):
    for kind in kinds:
        for dyn in DYNAMICS:
            for lo, hi in RANGES:
                I = [i for i, n in enumerate(notes) if n[0] == kind and n[1] == dyn and lo <= n[2] <= hi]
                if I: yield "%-6s %s %d-%d" % (kind, dyn, lo, hi), I


def numbers(v): return " ".join("   -" if np.isnan(q) else "%4.0f" % q if abs(q) >= 10 else "%4.1f" % q for q in np.atleast_1d(v))


def before(notes):
    print("The air above the 4th harmonic, dB against its later level: 200 150 100 50 20 ms before the note arrives")
    for name, I in groups(notes):
        if " ff" in name: continue
        R = []
        for i in I:
            x, m = notes[i][3], notes[i][2]; f0 = pitch(x, m); own, air = level(band(x, .7 * f0, 2.5 * f0), .02), level(band(x, max(3.5 * f0, 1500), 9000), .02); s = slice(int(.5 * len(x)), int(.72 * len(x))); t = int(np.argmax(own > np.median(own[s]) * .316)); B = np.median(air[s])
            R.append([db(np.median(air[t - int((q + .02) * SR):t - int(q * SR)]) / B) if t > (q + .02) * SR else np.nan for q in (.2, .15, .1, .05, .02)])
        print(name, numbers(np.nanmedian(R, 0)))


def main():
    warnings.filterwarnings("ignore"); a = sys.argv[1:]
    if len(a) < 2 or a[1] not in ("held", "starts", "ends", "before"): raise SystemExit(__doc__)
    notes = recorded(a[0]); print(len(notes), "recorded notes")
    if a[1] == "before": return before(notes)
    params = {k: float(v) for k, v in (q.split("=", 1) for q in a[2:] if "=" in q)}; builds = [os.path.abspath(q) for q in a[2:] if "=" not in q] or [HERE]; f = dict(held=held, starts=start, ends=end)[a[1]]
    if a[1] == "ends": notes = [n for n in notes if n[0] == "nonvib"]
    sets = [("Iowa", [f(n[3], n[2]) for n in notes])]
    with ThreadPoolExecutor(os.cpu_count()) as p:
        for k, b in enumerate(builds): sets.append(("build %d" % (k + 1), list(p.map(lambda n: f(synth(b, n, params, after=.05 if a[1] != "ends" else 1), n[2]), notes))))
    if a[1] != "held":
        print("ms the air is ahead of the note, ms the note takes to swell, dB of air just before it" if a[1] == "starts" else "ms from -3 to -20 dB, cents of sag at -12 dB")
        for name, I in groups(notes): print(name, " | ".join(n + " " + numbers(np.median([R[i] for i in I], 0)) for n, R in sets))
        return
    iowa = sets[0][1]; tone = np.array([r["tone"] for r in iowa])
    for what, title, floor, kinds in (("tone", "Each harmonic's level, dB (the strongest 0)", -55, ("nonvib", "vib")), ("drift", "Each harmonic's slow drift, dB", -45, ("nonvib", "vib")), ("swing", "Each harmonic's swing with the vibrato, dB", -45, ("vib",)), ("travel", "How far each harmonic travels in all, dB", -32, ("nonvib", "vib"))):
        print("\n%s: harmonics 1 to 10, those the real flute has above %d dB" % (title, floor))
        for name, I in groups(notes, kinds):
            for n, R in sets: print("%-18s %-8s" % (name, n), numbers(np.nanmedian(np.where(tone[I] > floor, np.array([R[i][what] for i in I]), np.nan), 0)[:10]))
    print("\nThe breath between the harmonics, dB against the note: " + ", ".join("%g-%g kHz" % (lo / 1000, hi / 1000) for lo, hi in AIR))
    for name, I in groups(notes, ("nonvib",)):
        for n, R in sets: print("%-18s %-8s" % (name, n), numbers(np.nanmedian([R[i]["air"] for i in I], 0)))
    ok = tone > -48
    for n, R in sets[1:]: d = np.array([r["tone"] for r in R]) - tone; print("\n%s: harmonics %.1f dB from the real flute's (rms within a note, mean square over notes)" % (n, np.sqrt(np.mean([np.nanmean(q[o] ** 2) for q, o in zip(d, ok)]))), end="")
    print("\nVibrato in cents at pp, mf, ff: " + " | ".join(n + " " + numbers([np.median([r["cents"] for r, q in zip(R, notes) if q[0] == "vib" and q[1] == d]) for d in DYNAMICS]) for n, R in sets))


if __name__ == "__main__": main()
