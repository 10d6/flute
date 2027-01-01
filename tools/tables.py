"""
Generates the flute's tables and reference numbers from the research model.

  src/model/Tables.h           every fingering's air column as resonances, and the player's settings (from tools/range.json)
  tests/reference/notes.csv    what the research model plays: 38 notes at pp, mf, ff
  tests/reference/traces.csv   air velocity at the embouchure hole, sample for sample, for a few notes
  tests/reference/targets.csv  the same numbers for the University of Iowa's flute, as measured in the research

The model lives in 10d6/instrument-research (tools/analysis/flute_*.py; private). Its commit is recorded in what
this writes. The reference notes have no vibrato or wander.

Usage (needs numpy, scipy, numba; about 15 seconds on two cores once compiled):
  python3 tools/tables.py ../instrument-research            write the files
  python3 tools/tables.py ../instrument-research --check    make them again and compare with the ones here
"""
import json, os, re, subprocess, sys
for v in ("OMP_NUM_THREADS", "OPENBLAS_NUM_THREADS", "MKL_NUM_THREADS"): os.environ[v] = "1"   # the fits repeat exactly
from multiprocessing import Pool
import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FILES = ("src/model/Tables.h", "tests/reference/notes.csv", "tests/reference/traces.csv", "tests/reference/targets.csv")
LOUD = dict(pp=0., mf=.5, ff=1.)
SETTINGS = ("pressure", "distance", "thickness", "offset", "width", "cover")
HARMONICS, MAX_MODES = 12, 32
SECONDS, STEADY = 1.4, (.9, .48)       # length of a reference note; where it is measured, and for how long
TRACES = (("C4", "ff"), ("G#4", "mf"), ("A4", "mf"), ("E5", "pp"), ("C6", "ff"), ("C7", "mf"))
TRACE_STEP, TRACE_LENGTH = 97, .3      # every 97th sample at 176.4 kHz (prime, so it doesn't lock to a pitch), seconds
KICK = .1                              # m/s in the first resonance, to start a trace: from nothing, rounding decides when a note begins
# Lip distance and jet thickness, as factors, for notes that otherwise jump to another resonance (docs/PLAN.md, PRs 2 and 4).
CORRECTIONS = {"E5": (1.04, 1.06)}   # loud, it now and then split into two notes a fifth apart
# The tongued start, one rule for every note (tools/fit_starts.cpp). The research has two that meet at G#4; its low one squeaked, two
# octaves too high, on nearly every hard start. Extra pressure, distance and thickness factors, periods held, periods of rise,
# the nudge at the note's own pitch and its periods.
STARTS = dict(pp=(.388, .831, .700, 18.8, 18.6, .589, 24.6), mf=(-.329, 1.218, 1.464, 21.4, 25, .793, 25), ff=(-.400, .978, 1.448, 8, 25, .997, 25))
# Vibrato's swing: pressure, width, cover. Fitted again to the Iowa flute on nine notes, since the lips and starts changed (PR 5).
VIBRATO = dict(pp=(.3, .1, .03), mf=(.3, .1, .13), ff=(.3, .1, .22))
STILL = dict(pressure=0, offset=0, width=0)


def research(path):
    sys.path.insert(0, os.path.join(path, "tools", "analysis"))
    import flute_play
    P = flute_play; B = P.B
    if "B3" not in B.FING:       # a B foot: one more key, open for every note but the low B
        for f in (B.z_tube, B.radiation): f.__defaults__ = tuple(B.B_FOOT if v is B.C_FOOT else v for v in f.__defaults__)
        B.FING = {"B3": "X" * 17, **{n: s + "O" for n, s in B.FING.items()}}
        P.NOTES = list(B.FING); P.F0 = {n: float(B.hz(B.midi(n))) for n in P.NOTES}
        P.NOTE.clear(); P.NOTE.update(CORRECTIONS)
    return P


with open(os.path.join(ROOT, "tools", "range.json")) as f: RANGE = json.load(f)


def held(P, n, d):
    """The settings that hold a note at pp, mf or ff: between two points of tools/range.json, on Fletcher's rules, with the note's own correction."""
    x = (P.B.midi(n) - RANGE["first"]) / (RANGE["last"] - RANGE["first"]) * (len(RANGE[d]) - 1); i = min(int(x), len(RANGE[d]) - 2)
    v = (1 - x + i) * np.array(RANGE[d][i]) + (x - i) * np.array(RANGE[d][i + 1]); q = P.J.player(P.F0[n]); w, h = P.NOTE.get(n, (1, 1))
    return dict(pm=q["p"] * np.exp(v[0]), W=q["W"] * np.exp(v[1]) * w, h=q["h"] * np.exp(v[2]) * h, y0=float(min(np.exp(v[3]), 1.4)),
                width=float(np.clip(v[4], .12, 1)), cover=float(np.clip(v[5], -.6, 1.2)), dyn=LOUD[d])


def bends(P, n, hz):
    """Cents each resonance moves per 100 % more cover, from a step of 2 %. The research takes a step of 40 %, across which
    three resonances (A4, G5 and G#5, five or more times the note) get paired with a neighbour and seem to move ten times too far."""
    B = P.B; f = np.arange(150., 9000, 1); hole = B.corr(B.midi(n)) * B.z_flanged(f, B.EMB["r_out"], B.breath(0)); z = B.z_tube(f, B.FING[n], B.breath, slide=P.SLIDE)
    less, more = (np.array([q[0] for q in B.minima(f, z + k * hole, 9e9)]) for k in (.99, 1.01)); near = lambda x, v: v[np.argmin(abs(v - x))]
    return np.array([B.cents(near(x, more), near(x, less)) / .02 for x in hz])


def radiated(P, n, modes, rounds=60):
    """How much each resonance's velocity and displacement add to the radiated sound. The embouchure and the open holes
    are separate sources; the research adds their powers, as a filter with peaks up to 30 dB high between the harmonics. Those
    peaks are the air column's own, so weights on its resonances give the same sound with no filter. The phase is free,
    so it is found by turns: fit, keep the phase, fit again. Returns the weights and the worst error at a harmonic."""
    a, w, Q = modes; f0 = P.F0[n]; f = np.arange(150., 9000, 5); s = 2j * np.pi * f[:, None]
    A = a * s / (w**2 + s**2 + s * w / Q); Y = A.sum(1)
    want = P.B.radiation(f, P.B.FING[n], slide=P.SLIDE) * np.abs(Y); F = np.hstack([A, A * (w / s)])
    k = np.arange(1, int(9000 / f0) + 1) * f0; off = np.abs(1200 * np.log2(f[:, None] / k)).min(1)
    W = (.15 + np.exp(-(off / 60)**2)) / want * np.where(f < 6000, 1, .4)      # near the harmonics counts most
    M = np.vstack([(F * W[:, None]).real, (F * W[:, None]).imag]); m = M.shape[1]
    inverse = np.linalg.pinv(np.vstack([M, 1e-3 * np.linalg.norm(M, axis=0).max() * np.eye(m)])); phase = Y / np.abs(Y)
    for _ in range(rounds):
        b = want * phase * W; g = inverse @ np.concatenate([b.real, b.imag, np.zeros(m)]); y = F @ g; phase = y / np.abs(y)
    e = np.interp(k, f, np.abs(20 * np.log10(np.abs(y) / want)))
    return g[:len(a)], g[len(a):], float(e[k < 5000].max())


def flows(P, n, f):
    """The flow out of every open hole and out of the foot, for one unit out of the lips' hole, and how far each is from the lips (m).
    As the research's radiation(), which adds only their powers; this keeps their phases."""
    B = P.B; foot = B.B_FOOT; mm = 1e-3; holes = B.HOLES + foot[0]; X = [sum(h[0] for h in B.HEAD) + P.SLIDE]
    for H in holes: X.append(X[-1] + H[1] * mm)
    def back(p, u, x0, x1, r1=B.R_BORE, r2=B.R_BORE):
        m = max(1, int(np.ceil((x1 - x0) / .04))); L = (x1 - x0) / m
        for i in range(m)[::-1]:
            c = B.cone(f, L, 2 * (r1 + (r2 - r1) * i / m), 2 * (r1 + (r2 - r1) * (i + 1) / m), B.breath(x0 + L * (i + .5))); p, u = c[0] * p + c[1] * u, c[2] * p + c[3] * u
        return p, u
    end = X[-1] + foot[1] * mm; u = np.ones_like(f, complex); p = B.z_rad(f, B.R_BORE, B.breath(end)); out = [(end, u)]
    p, u = back(p, u, X[-1], end)
    for H, s, x, before in list(zip(holes, B.FING[n], X[1:], X[:-1]))[::-1]:
        za, Zs = B.hole_z(f, H, s == "O", B.breath(x)); p = p + za / 2 * u; q = p / Zs
        if s == "O": out.append((x, q))
        u = u + q; p = p + za / 2 * u; p, u = back(p, u, before, x)
    x = X[0] - P.SLIDE; p, u = back(p, u, x, X[0], 9.9 * mm, 9.9 * mm)
    for L, r1, r2 in B.HEAD[::-1]: p, u = back(p, u, x - L, x, r1, r2); x -= L
    c = B.cone(f, B.CORK[0], 2 * B.CORK[1], 2 * B.CORK[2], B.breath(0)); u = u + p * c[2] / c[0]      # into the tube: out of the lips' hole is -u
    q = np.array([-o[1] / u for o in out]); assert np.allclose(np.sqrt(1 + (np.abs(q)**2).sum(0)), B.radiation(f, B.FING[n], slide=P.SLIDE))
    return np.array([o[0] for o in out]), q


def from_holes(P, n, modes):
    """The open holes and the foot as one source, for the microphones (src/model/Mics.h): where it is, and how much each
    resonance's velocity and displacement add to it. Its strength is the average over all directions, its phase that of the average."""
    a, w, Q = modes; f0 = P.F0[n]; k = np.arange(1, int(9000 / f0) + 1) * f0; played = (k[:, None] * 2 ** (np.linspace(-20, 20, 5) / 1200)).ravel()      # what the note excites
    f = np.r_[np.arange(150., 9000, 5), played]; heavy = np.r_[np.full(len(f) - len(played), .1), 3 / (played / f0) ** .5]; s = 2j * np.pi * f[:, None]
    A = a * s / (w**2 + s**2 + s * w / Q); Y = A.sum(1); x, q = flows(P, n, f)
    first = np.abs(q[:, np.argmin(np.abs(f - f0))])**2; at = float(first @ x / first.sum())
    c = np.linspace(-1, 1, 81); F = np.array([(q * np.exp(2j * np.pi * f / 343.4 * (x[:, None] - at) * v)).sum(0) for v in c])
    H = np.sqrt((np.abs(F)**2).mean(0)) * np.exp(1j * np.angle(F.mean(0))); want = H * Y
    W = heavy / (np.maximum(np.abs(H), .1) * np.abs(Y)) * np.where(f < 6000, 1, .4)
    G = np.hstack([A, A * (w / s)]) * W[:, None]; M = np.vstack([G.real, G.imag]); m = M.shape[1]; b = want * W
    g = np.linalg.lstsq(np.vstack([M, .1 * np.eye(m)]), np.concatenate([b.real, b.imag, np.zeros(m)]), rcond=None)[0]
    got = np.hstack([A, A * (w / s)]) @ g; e = np.abs(got - want) / np.abs(Y); e = e[len(f) - len(played) + 2::5][k < 5000]
    return at, g[:len(a)], g[len(a):], float(e.max())


def play(P, n, s, seed):
    """A held note. It starts as the C++ flute's do, with breath noise and a swing of the jet at the note's own pitch; the research's own starts can't begin every note."""
    J = P.J; N = int(SECONDS * J.FS); t = np.arange(N) / J.FS; c = P.shape(n, s, N, wander=STILL); swing = t * P.F0[n] / 25
    c["pm"] *= P.rise(t * P.F0[n] / 20)
    nudge = .4 * .8 * (.5 - .5 * np.cos(2 * np.pi * np.minimum(swing, 1))) * np.sin(2 * np.pi * P.F0[n] * t)
    return J.blow(P.tube(n)[0], c["pm"], c["W"], c["h"], c["y0"], c["width"], J.jet_noise(N, .006, seed) + nudge, c["cover"])


def trace(P, n, s):
    """The held settings from the first sample, set going by a kick."""
    J = P.J; N = int(TRACE_LENGTH * J.FS) + 1; o = np.ones(N); a, w, Q = P.tube(n)[0][:3]
    return J.run(a, w, Q, s["pm"] * o, s["W"] * o, s["h"] * o, s["y0"] * .4 * s["h"] * o, 0 * o, J.FS, J.RHO, J.CP, J.ALPHA_VC, J.GROWTH, J.ST0, KICK, s["width"] * o, P.tube(n)[0][4], s["cover"] * o)[::TRACE_STEP]


def note(job):
    """One semitone: its air column, and what it plays at each loudness."""
    path, n = job; P = research(path); D = P.load(os.path.join(path, "data/woodwind_model")); J, B = P.J, P.B
    (a, w, Q, error, _), rad = P.tube(n); bend = bends(P, n, w / 2 / np.pi); P._M[n] = (a, w, Q, error, bend)      # play() uses these too
    v_, z_, worst = radiated(P, n, (a, w, Q))
    at, hv, hz_, off = from_holes(P, n, (a, w, Q))
    air = dict(midi=B.midi(n), name=n, worst=worst, at=at, off=off, modes=[tuple(map(float, m)) for m in zip(a, w / 2 / np.pi, Q, bend, v_, z_, hv, hz_)])
    rows, traces = [], {}
    for d, dyn in LOUD.items():
        s = held(P, n, d)
        for seed in range(1, 5):
            v = play(P, n, s, seed); q = J.analyse(v, P.F0[n], HARMONICS, *STEADY, rad); r = q[1] / P.F0[n]
            if abs(r - round(r)) < .06 and r > .9 and q[2][0] > .03: break
        else: raise RuntimeError(f"{n} at {d} doesn't sound")      # not sys.exit, which would hang the pool
        rows.append([air["midi"], d, "%.3f" % q[0], "%.2f" % q[4]] + ["%.1f" % max(x, -80) for x in q[3]])
        if (n, d) in TRACES: traces[n, d] = trace(P, n, s)
    return air, rows, traces


def header(airs, rows, P, D, commit):
    J = P.J; g = lambda x: "%.9g" % x; row = lambda v: "{" + ", ".join(g(x) for x in v) + "}"
    o = ["// Generated by tools/tables.py from the research model: don't edit by hand.", f"// instrument-research {commit}",
         "#pragma once", "", "namespace flute {", "",
         "// A resonance of the air column, driven by the pressure p (Pa) at the embouchure hole:",
         "//   x' = strength p - (w/q) x - w^2 z,  z' = x,  w = 2 pi hz.",
         "// The air moves in the hole at the sum of x (m/s). What radiates is the sum of",
         "// fromVelocity x + fromDisplacement w z: the hole and the open tone holes together, as a velocity at the hole.",
         "struct Mode {", "  double strength, hz, q;", "  double bend;   // cents it moves when the lips cover the hole 100 % more",
         "  double fromVelocity, fromDisplacement;", "  double holesFromVelocity, holesFromDisplacement;   // the same for the open holes alone; the hole at the lips is the sum of x",
         "};", "",
         f"inline constexpr int kMaxModes = {MAX_MODES};", "", "struct AirColumn {", "  int midi;                    // the note this fingering plays",
         "  double distance, thickness;  // this note's own correction to the lips, as factors", "  double holesAt;              // m from the lips: where the open holes sound from", "  int modeCount;", "  Mode modes[kMaxModes];", "};", "",
         f"inline constexpr int kLowestNote = {airs[0]['midi']}, kHighestNote = {airs[-1]['midi']};", "",
         f"inline constexpr AirColumn kAirColumns[{len(airs)}] = {{"]
    for b in airs:
        if len(b["modes"]) > MAX_MODES: sys.exit("raise MAX_MODES")
        o += [f"  {{{b['midi']}, {', '.join(g(x) for x in P.NOTE.get(b['name'], (1, 1)))}, {b['at']:.4f}, {len(b['modes'])}, {{   // {b['name']}"] + ["    " + row(m) + "," for m in b["modes"]] + ["  }},"]
    V, W = VIBRATO, D["wander"]
    line = lambda v: "{" + ", ".join(row(x) for x in v) + "}"
    o += ["};", "", "// The jet.", f"inline constexpr double kAirDensity = {g(J.RHO)};        // kg/m3", f"inline constexpr double kHoleArea = {g(J.S_OPEN)};    // m2, what the lips leave open",
          f"inline constexpr double kWaveSpeed = {g(J.CP)};          // of a bend travelling along the jet, as a fraction of the jet's speed",
          f"inline constexpr double kGrowth = {g(J.GROWTH)};             // of that bend, per jet thickness travelled",
          f"inline constexpr double kGrowthStops = {g(J.ST0)};       // at this frequency x thickness / speed", f"inline constexpr double kVortexLoss = {g(J.ALPHA_VC)};",
          "inline constexpr double kJetHalfWidth = 0.4;      // over its thickness", "inline constexpr double kBreathNoise = 0.006;     // rms movement of the jet, in thicknesses", "",
          "// The player (tools/range.json, from tools/fit_range.cpp): how a note is held at pp, mf and ff, at evenly spaced points",
          "// from kLowestNote to kHighestNote, with straight lines between them. The first four are natural logarithms: of factors on",
          "// 0.8 Pa per Hz, (1.8 + 100/sqrt(Hz)) mm and 0.8 mm (262/Hz)^0.25, and of the jet's aim off the edge in half-widths.",
          "// Width is a share of the hole's, cover how much more than usual the lips cover it. Rush and hiss are the breath noise", "// below and above about 1 kHz, as logarithms of multiples of kBreathNoise (fitted to the Iowa flute's noise between harmonics).",
          "struct Setting { double pressure, distance, thickness, offset, width, cover, rush, hiss; };", f"inline constexpr int kRangePoints = {len(RANGE['mf'])};",
          "inline constexpr Setting kRange[3][kRangePoints] = {"]
    for d in LOUD: o += [f"  {{   // {d}"] + ["    " + row(v) + "," for v in RANGE[d]] + ["  },"]
    hz = {(r[0], r[1]): float(r[2]) for r in rows}
    o += ["};", "", "// How far off equal temperament at A = 440 each note sounds at pp, mf and ff, cents, if the player lets it.", "inline constexpr double kDrift[kHighestNote - kLowestNote + 1][3] = {"]
    o += ["  {" + ", ".join("%.1f" % P.B.cents(hz[b["midi"], d], P.F0[b["name"]]) for d in LOUD) + f"}},  // {b['name']}" for b in airs]
    o += ["};", "", "// A tongued start: extra pressure (a fraction), and factors on distance and thickness, held for some periods of the",
          "// note and then eased away, while the pressure rises over other periods.",
          "// The jet is also swung at the note's own pitch, by `nudge` half-widths, over `nudgePeriods`.", "struct Tongue { double pressure, distance, thickness, held, rise, nudge, nudgePeriods; };",
          "inline constexpr Tongue kTongue[3] = {"] + ["  " + row(STARTS[d]) + f",  // {d}" for d in LOUD]
    o += ["};", "",
          "// Vibrato's swing at full depth: pressure and width as fractions, and cover, which falls as the pressure rises.",
          "struct Swing { double pressure, width, cover; };", "inline constexpr Swing kVibrato[3] = {"] + ["  " + row(V[d]) + f",  // {d}" for d in LOUD]
    o += ["};", "", "// Slow random movement (0.7 to 6 Hz) of a held note, rms, as fractions.", f"inline constexpr double kWanderPressure = {g(W['pressure'])}, kWanderWidth = {g(W['width'])};", "", "}  // namespace flute", ""]
    return "\n".join(o)


def targets(P, D):
    """Iowa's flute on the model's scale: its level has one constant added, and so has its pitch."""
    os.chdir(D["path"]); I = P.J.iowa(); R = []
    for n in P.NOTES:
        for d in LOUD:
            if (d, n) in I:
                h, noise, cents, level = I[d, n]
                R.append([P.B.midi(n), d, "%.1f" % (cents + D["pitch_offset_cents"]), "%.1f" % (level + D["level_offset_db"]), "%.1f" % noise] + ["%.1f" % x for x in h])
    return R


def make(path):
    if subprocess.run(["git", "-C", path, "status", "--porcelain", "tools/analysis", "data/woodwind_model", "data/woodwind_measurements"], capture_output=True, text=True, check=True).stdout:
        sys.exit("instrument-research has uncommitted changes: commit them first, so the recorded commit is true")
    commit = subprocess.run(["git", "-C", path, "rev-parse", "--short=10", "HEAD"], capture_output=True, text=True, check=True).stdout.strip()
    P = research(path); D = P.load(os.path.join(path, "data/woodwind_model")); D["path"] = path
    with Pool(os.cpu_count()) as pool: R = pool.map(note, [(path, n) for n in P.NOTES], 1)
    print("the holes alone, at harmonics below 5 kHz: off by %.2f of the lips' own at worst, median of the notes' worst %.2f" % (max(r[0]["off"] for r in R), np.median([r[0]["off"] for r in R])))
    print("radiation at harmonics below 5 kHz: worst error %.1f dB, median of the notes' worst %.1f" % (max(r[0]["worst"] for r in R), np.median([r[0]["worst"] for r in R])))
    rows = [r for _, q, _ in R for r in q]; T = {k: v for _, _, t in R for k, v in t.items()}
    head = f"# generated by tools/tables.py from instrument-research {commit}\n"
    text = lambda names, R: ",".join(names) + "\n" + "".join(",".join(map(str, r)) + "\n" for r in R); hs = lambda k: [f"h{i}_db" for i in range(1, k + 1)]
    notes = head + text("midi loudness pitch_hz level_db_1p5m".split() + hs(HARMONICS), rows)
    traces = head + f"# held settings from the start, set going by {KICK} m/s in the first resonance\n" + text(["sample"] + [f"v_{P.B.midi(n)}_{d}" for n, d in TRACES], [[i * TRACE_STEP] + ["%.7g" % T[k][i] for k in TRACES] for i in range(len(T[TRACES[0]]))])
    aims = head + "# measured from the University of Iowa MIS flute, without vibrato; one constant each added to pitch and level to match the model's scale\n" + text("midi loudness cents_re_et level_db_1p5m noise_1_8khz_db".split() + hs(8), targets(P, D))
    return header([r[0] for r in R], rows, P, D, commit), notes, traces, aims


NUMBER = re.compile(r"(?<![A-Za-z_0-9.#])-?\d+(?:\.\d+)?(?:e[-+]?\d+)?")


def compare(name, new):
    """Another machine's fits can differ in the last digits, so numbers may differ by 1 part in 100 000, or one unit in a CSV's last place."""
    with open(os.path.join(ROOT, name)) as f: old = f.read()
    skip = lambda s: "\n".join(l for l in s.split("\n") if "instrument-research " not in l)
    old, new = skip(old), skip(new)
    if NUMBER.sub("#", old) != NUMBER.sub("#", new): return f"{name}: the text or layout differs"
    tol = .11 if name.endswith(("notes.csv", "targets.csv")) else 1e-6
    bad = sum(abs(float(a) - float(b)) > max(tol, 1e-5 * abs(float(a))) for a, b in zip(NUMBER.findall(old), NUMBER.findall(new)))
    return f"{name}: {bad} numbers differ" if bad else None


if __name__ == "__main__":
    args = [a for a in sys.argv[1:] if a != "--check"]
    if len(args) != 1: sys.exit(__doc__)
    out = make(os.path.abspath(args[0]))
    if "--check" in sys.argv:
        bad = [b for b in map(compare, FILES, out) if b]
        print("\n".join(bad) or "OK: the tables are what the research model gives"); sys.exit(bool(bad))
    for name, text in zip(FILES, out):
        with open(os.path.join(ROOT, name), "w") as f: f.write(text)
        print(name, len(text) // 1024, "KB")
