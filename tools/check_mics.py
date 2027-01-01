"""
Checks the microphones against the full calculation: every open hole by itself, each at its own distance, as tools/tables.py works them out from
the bore. The synth plays all 38 notes, dry, with the mics at seven angles; only the tone is compared, not the level.

  python3 tools/check_mics.py ../instrument-research [BUILD]

The synth's short cuts (src/model/Mics.h): all open holes as one source, its strength through the tube's resonances, and shelves for the head.
BUILD defaults to build/flute_render. Needs what tools/tables.py needs, and soundfile. About a minute.
"""
import os, sys
from concurrent.futures import ThreadPoolExecutor
import numpy as np
import mics, recordings as R, tables

ANGLES = (-90, -60, -30, 0, 45, 90, 180); STILL = {"room.on": 0, "mic.sway": 0, "air": 0, "wander": 0, "vibrato.depth": 0, "dynamics.vel": 0}
C = 343.4; AIM, HEIGHT, DISTANCE, APART = .35, 10, 1.5, .5; FLUTE, LENGTH, HEAD = (-78, -12), .65, np.array([-.1, 0, 0])      # as Mics.h's defaults


def towards(angle, height): a, h = np.radians(angle), np.radians(height); return np.array([np.cos(h) * np.cos(a), np.cos(h) * np.sin(a), np.sin(h)])


def heard(f, x, q, angle):
    """Each harmonic's amplitude at the two microphones, from the lips' hole with the head behind it and from every hole at x with flow q."""
    axis = towards(*FLUTE); a = np.radians(angle); out = []
    for side in (-.5, .5):
        m = axis * AIM * LENGTH + DISTANCE * towards(angle, HEIGHT) + side * APART * np.array([-np.sin(a), np.cos(a), 0]); v = m - HEAD; turn = np.arccos(v[0] / np.linalg.norm(v)); near = np.linalg.norm(m); k = 2 * np.pi * f / C
        p = np.array([np.sqrt(np.interp(turn, mics.FINE, mics.cap(g)) / (np.trapezoid(mics.cap(g) * np.sin(mics.FINE), mics.FINE) / 2)) for g in f]) * np.exp(-1j * k * near) / near
        for xi, qi in zip(x, q): d = np.linalg.norm(m - axis * xi); p = p + qi * np.exp(-1j * k * d) / d
        out.append(np.abs(p))
    return out


def harmonics(x, f): w = np.hanning(len(x)); t = np.arange(len(x)) / R.SR; return np.abs(np.exp(-2j * np.pi * np.outer(f, t)) @ (x * w))


def main():
    if len(sys.argv) < 2: raise SystemExit(__doc__)
    build = os.path.abspath(sys.argv[2]) if len(sys.argv) > 2 else R.HERE; P = tables.research(os.path.abspath(sys.argv[1])); err = {a: [] for a in ANGLES}
    def sound(m, params): return R.render(build, [{"t": 0, "on": m, "vel": 80}, {"t": 2, "off": m}], {**STILL, **params}, 2)[R.SR:int(1.6 * R.SR)]
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        for n in P.B.FING:
            m = P.B.midi(n); all_ = pool.map(lambda p: sound(m, p), [{"mic.on": 0}] + [{"mic.angle": a} for a in ANGLES]); plain = next(all_)[:, 0]
            f = np.arange(1, 9) * R.pitch(np.r_[plain, plain, plain], m); f = f[f < 8000]; x, q = tables.flows(P, n, f); W = harmonics(plain, f); part = W ** 2 / (W ** 2).sum(); strong = W > .01 * W.max(); free = np.sqrt(1 + (np.abs(q) ** 2).sum(0))
            for a, s in zip(ANGLES, all_):
                got = np.hypot(*(harmonics(s[:, c], f) for c in (0, 1))) / W; want = np.hypot(*heard(f, x, q, a)) / free; d = 20 * np.log10(got / want); d -= (part * d).sum(); err[a].append((np.sqrt((part * d * d).sum()), np.sqrt(np.mean(d[strong] ** 2))))
    print("The synth's tone against the full calculation, dB rms: weighted by loudness, and over every harmonic above -40 dB (medians of 38 notes)")
    for a in ANGLES: e = np.array(err[a]); print("%4d degrees: %.1f (90 %% below %.1f), %.1f" % (a, np.median(e[:, 0]), np.percentile(e[:, 0], 90), np.median(e[:, 1])))


if __name__ == "__main__": main()
