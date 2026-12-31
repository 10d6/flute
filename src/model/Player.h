// What the player does: how to blow each note at a loudness, how a note is
// started and stopped, and how steadily it is held. Follows
// instrument-research's flute_play.py, but for how notes start (PR 4), slur and
// end; the numbers are in Tables.h.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "Tables.h"

namespace flute {

inline constexpr double kPi = 3.14159265358979323846;

inline double nominalHz(int midi) { return 440 * std::exp2((midi - 69) / 12.0); }

// The lips and the breath at one moment.
struct Hold {
  double pressure = 0;      // Pa in the mouth
  double distance = 0.008;  // m from the lips to the edge
  double thickness = 8e-4;  // m, the jet's
  double offset = 0.3;      // the jet's aim off the edge, in its half-widths
  double width = 0.8;       // the share of the hole's width it covers
  double cover = 0;         // how much more than usual the lips cover the hole
  double rush = 0, hiss = 1;   // breath noise moving the jet, below and above about 1 kHz
  double nudge = 0;         // the jet swung at the note's own pitch, in its half-widths
};

// Between the three rows of a table for pp, mf and ff. loudness: 0 = pp, 0.5 = mf, 1 = ff.
struct Between {
  explicit Between(double loudness) {
    const double y = std::clamp(loudness, 0.0, 1.0) * 2;
    row = y < 1 ? 0 : 1;
    part = y - row;
  }
  double operator()(double a, double b) const { return a + (b - a) * part; }
  int row;
  double part;
};

// ratio: the pitch over the fingering's own. The air column is scaled by it, and
// the jet's speed with it, which keeps the jet's delay the same part of a period.
// range: other settings than the tables', for fitting.
using Range = Setting[3][kRangePoints];
// overblow: 0 to 1, the jet turned towards the note's harmonics, up to the 8th. It is
// blown as the note three octaves up would be, or part of the way there; which
// harmonic that brings out is up to the jet and the air column.
inline Hold holdFor(const AirColumn& column, double loudness, double ratio = 1, double overblow = 0, const Range& range = kRange) {
  const double blown = column.midi + 36 * overblow, f = 440 * std::exp2((blown - 69) / 12);
  const double x = std::min((blown - kLowestNote) / (kHighestNote - kLowestNote), 1.0) * (kRangePoints - 1);
  const int i = std::min(static_cast<int>(x), kRangePoints - 2);
  const Between mix(loudness);
  const auto at = [&](double Setting::* s) {
    const auto on = [&](const Setting* row) { return row[i].*s + (row[i + 1].*s - row[i].*s) * (x - i); };
    return mix(on(range[mix.row]), on(range[mix.row + 1]));
  };
  Hold h;
  h.pressure = 0.8 * f * std::exp(at(&Setting::pressure)) * ratio * ratio;
  h.distance = (1.8 + 100 / std::sqrt(f)) * 1e-3 * std::exp(at(&Setting::distance)) * column.distance;
  h.thickness = 0.8e-3 * std::pow(262 / f, 0.25) * std::exp(at(&Setting::thickness)) * column.thickness;
  h.offset = std::min(std::exp(at(&Setting::offset)), 1.4);
  h.width = std::clamp(at(&Setting::width), 0.12, 1.0);
  h.cover = std::clamp(at(&Setting::cover), -0.6, 1.2);
  h.rush = std::exp(at(&Setting::rush));
  h.hiss = std::exp(at(&Setting::hiss));
  return h;
}

inline constexpr double kOverblownSharp = 28;   // cents: the median over 30 notes

// The player's tuning: a ratio for `start` and `moveTo` that puts a note in tune.
// steady: 1 = at every loudness; 0 = at mf only, and flat when soft and sharp
// when loud, as a flute does by itself.
inline double inTune(int midi, double loudness, double steady, double overblow = 0) {
  const double* drift = kDrift[midi - kLowestNote];
  const Between mix(loudness);
  const double off = mix(drift[mix.row], drift[mix.row + 1]);
  const double turned = kOverblownSharp * (0.5 - 0.5 * std::cos(kPi * std::clamp(overblow / 0.45, 0.0, 1.0)));
  return std::exp2(-(drift[1] + steady * (off - drift[1]) + turned) / 1200);
}

// The harmonic a note begins on when it is overblown from the start: the nearest.
inline double startsOn(double overblow) { return std::round(std::exp2(3 * overblow)); }

// Small repeatable random numbers.
class Random {
 public:
  void seed(std::uint32_t s) { state = s * 747796405u + 2891336453u; }
  double uniform() {   // 0 to 1
    state = state * 747796405u + 2891336453u;
    const std::uint32_t w = ((state >> ((state >> 28) + 4)) ^ state) * 277803737u;
    return ((w >> 22) ^ w) * (1.0 / 4294967296.0);
  }
  double normal() { return std::sqrt(-2 * std::log(1 - uniform())) * std::cos(2 * kPi * uniform()); }

 private:
  std::uint32_t state = 1;
};

// Slow random movement of size 1 (rms): random values at each step, joined
// smoothly, less a slower copy so that it keeps returning to the middle.
class Drift {
 public:
  void start(double hz, double rate, Random& r) {
    step = hz / rate;
    at = r.uniform();
    from = r.normal();
    to = r.normal();
    slow = 0;
    follow = 1 - std::exp(-2 * kPi * kLowest / rate);
  }
  double next(Random& r) {
    const double v = from + (to - from) * at * at * (3 - 2 * at);
    at += step;
    if (at >= 1) {
      at -= 1;
      from = to;
      to = r.normal();
    }
    slow += (v - slow) * follow;
    return (v - slow) * kLevel;
  }

 private:
  static constexpr double kLowest = 0.7, kLevel = 1.466;
  double step = 0, at = 0, from = 0, to = 0, slow = 0, follow = 0;
};

// Breath, lip opening and lip cover swinging together. It comes in some time
// after the tongue, and goes on through slurs.
struct Vibrato {
  double depth = 0;       // 1 as measured on the Iowa flute
  double rate = 4.8;      // Hz
  double delay = 0.35;    // s from the tongued start; it grows over kVibratoGrows
};
inline constexpr double kVibratoGrows = 0.35;

// Flutter-tongue: a rolled r, which keeps cutting the breath.
struct Flutter {
  double depth = 0;       // 0 to 1
  double rate = 25;       // Hz
  double length = 0.35;   // s from the tongue; kFlutterOn or more: as long as the note
};
inline constexpr double kFlutterOn = 2;

// How a note is begun and held. The defaults are a machine's: nothing random.
struct Style {
  double tongue = 1;      // 0 breathed, 1 as the research starts notes
  double wander = 0;      // slow unsteadiness: 1 as measured on the Iowa flute
  double noise = 0;       // breath noise in the jet: 1 as in the research
  Vibrato vibrato{};
  Flutter flutter{};
  double puff = 0;        // more breath noise as the note begins, 0 to 1
  double overblow = 0;    // see holdFor
  const Tongue* shape = nullptr;   // instead of the tables' tongued start, for fitting
  const Hold* hold = nullptr;      // instead of the tables' settings, for fitting; `moveTo` returns to those
};

// Pressure while it rises: the jet's speed goes as its root, so this is the square
// of a smooth speed. A straight line makes a puff at the start.
inline double risen(double x) {
  const double v = 0.5 - 0.5 * std::cos(kPi * std::clamp(x, 0.0, 1.0));
  return v * v;
}

// How the player gets from one note to another without the tongue. A leap is
// helped along, by `leap` from 0 for a semitone to 1 for an octave or more: the
// jet eases off while the fingers move, and swings at the new note's pitch.
struct Slur {
  double lips;                    // s for the lips to reach the new note
  double ease, easeTime;          // how much narrower the jet gets, a fraction, and for how long, s
  double nudge, nudgePeriods;     // as in Tongue
  double least;                   // of that help, for the smallest step
};
inline constexpr Slur kSlur{0.010, 0.04, 0.014, 1.2, 20, 0.84};   // from a search over 54 slurs, most of them hard ones, with
                                                                 // less nudge than it asked for: 2 accents some notes by 5 dB

// One note in time. `next` gives the settings at each step of the control rate.
class Note {
 public:
  void setRate(double controlRate) { rate = controlRate; }

  void start(const AirColumn& column, double loudness, double ratio, const Style& style, std::uint32_t seed) {
    air = &column;
    f = nominalHz(column.midi) * ratio;
    goal = now = style.hold ? *style.hold : holdFor(column, loudness, ratio, style.overblow);
    overblow = style.overblow;
    left = 0;
    time = 0;
    stopping = sinceSlur = -1;
    wander = style.wander;
    vibrato = style.vibrato;
    flutter = style.flutter;
    puff = style.puff;
    swingSize = swingFor(loudness);
    random.seed(seed);
    breath.start(kWanderHz, rate, random);
    lips.start(kWanderHz, rate, random);
    unevenRate.start(kUnevenHz, rate, random);
    unevenDepth.start(kUnevenHz, rate, random);
    roll = 0;
    phase = random.uniform();   // players in a section don't swing together

    const auto logs = [](const Tongue& t) {
      return Tongue{std::log1p(t.pressure), std::log(t.distance), std::log(t.thickness), t.held, t.rise, t.nudge, t.nudgePeriods};
    };
    if (style.shape) {
      tongue = logs(*style.shape);
    } else {
      const Between mix(loudness);
      const Tongue a = logs(kTongue[mix.row]), b = logs(kTongue[mix.row + 1]);
      for (auto v : {&Tongue::pressure, &Tongue::distance, &Tongue::thickness, &Tongue::held, &Tongue::rise, &Tongue::nudge, &Tongue::nudgePeriods})
        tongue.*v = mix(a.*v, b.*v);
    }
    amount = style.tongue;
  }

  // A new loudness or pitch while it sounds, reached over `seconds`.
  void moveTo(double loudness, double ratio, double seconds) {
    goal = holdFor(*air, loudness, ratio, overblow);
    swingSize = swingFor(loudness);
    left = std::max({static_cast<int>(std::lround(seconds * rate)), left, 1});   // a slur's glide isn't cut short
  }
  // Another note without the tongue.
  void slurTo(const AirColumn& column, double loudness, double ratio) {
    const double apart = std::abs(column.midi - air->midi);
    leap = kSlur.least + (1 - kSlur.least) * std::clamp((apart - 1) / 11, 0.0, 1.0);
    sinceSlur = 0;
    air = &column;
    f = nominalHz(column.midi) * ratio;
    moveTo(loudness, ratio, kSlur.lips);
  }
  void setWander(double w) { wander = w; }
  void setVibrato(const Vibrato& v) { vibrato = v; }
  void setFlutter(const Flutter& v) { flutter = v; }
  void setOverblow(double v) { overblow = v; }   // from the next moveTo or slur
  // The slur's help without a slur: the player makes sure of the note.
  void steer() {
    if (sinceSlur < 0) sinceSlur = 0, leap = 1;
  }

  // The breath falls away over `seconds`.
  void stop(double seconds) {
    if (stopping >= 0) return;
    stopping = 0;
    stopTime = std::max(seconds, 1e-3);
  }
  bool blowing() const { return stopping < stopTime; }

  Hold next() {
    Hold h = now;
    const double held = tongue.held / f, off = amount * (0.5 + 0.5 * std::cos(kPi * std::clamp((time - 0.5 * held) / held, 0.0, 1.0)));
    if (off != 0) {
      h.pressure *= std::exp(tongue.pressure * off);
      h.distance *= std::exp(tongue.distance * off);
      h.thickness *= std::exp(tongue.thickness * off);
    }
    // A swing at the note's own pitch as the tongue lets go, so that the right
    // resonance gets going before a higher one can take over.
    const double swing = time * f / tongue.nudgePeriods;
    h.nudge = tongue.nudgePeriods > 0 && swing < 1 ? std::max(amount, kLeastNudge) * tongue.nudge * (0.5 - 0.5 * std::cos(2 * kPi * swing)) : 0;
    if (sinceSlur >= 0) {
      const double t = sinceSlur * f / kSlur.nudgePeriods, e = sinceSlur / kSlur.easeTime;
      if (t < 1) h.nudge += leap * kSlur.nudge * (0.5 - 0.5 * std::cos(2 * kPi * t));
      if (e < 1) h.width *= 1 - leap * kSlur.ease * (0.5 - 0.5 * std::cos(2 * kPi * e));
      sinceSlur = t < 1 || e < 1 ? sinceSlur + 1 / rate : -1;
    }
    // Without the tongue the breath comes up more slowly and the lips open into the note.
    const double breathed = std::clamp(1 - amount, 0.0, 1.0);
    const double low = std::min(1.0, 440 / f), opens = kBreathedOpens * low;   // high notes can't wait: a lower one would take hold
    h.pressure *= risen(time / (tongue.rise / f + kBreathedRise * breathed * low));
    if (time < opens) h.width *= 1 - kBreathedClosed * breathed * (0.5 + 0.5 * std::cos(kPi * time / opens));
    const double b = breath.next(random), l = lips.next(random);
    h.pressure *= std::max(0.0, 1 + wander * kWanderPressure * b);
    h.width = std::clamp(h.width * (1 + wander * kWanderWidth * l), 0.1, 1.0);
    const double grown = std::clamp((time - vibrato.delay) / kVibratoGrows, 0.0, 1.0);
    const double faster = unevenRate.next(random), deeper = unevenDepth.next(random);
    if (vibrato.depth > 0 && grown > 0) {
      const double a = std::max(vibrato.depth * grown * (1 + kUnevenDepth * deeper), 0.0) * std::sin(2 * kPi * phase);
      h.pressure *= std::max(1 + swingSize.pressure * a, 0.1);
      h.width = std::clamp(h.width * (1 + swingSize.width * a), 0.1, 1.0);
      h.cover -= swingSize.cover * a;
    }
    phase += vibrato.rate * (1 + kUnevenRate * faster) / rate;
    phase -= std::floor(phase);

    const double rolling = flutter.length >= kFlutterOn ? 1 : 0.5 + 0.5 * std::cos(kPi * std::clamp((time - flutter.length) / (0.3 * flutter.length + 0.04), 0.0, 1.0));
    const double fluttered = flutter.depth * rolling;
    if (fluttered > 0) {
      // The tongue shuts quickly and opens more slowly. Air rushes past it.
      const double shut = roll < 0.3 ? 0.5 - 0.5 * std::cos(kPi * roll / 0.3) : 0.5 + 0.5 * std::cos(kPi * (roll - 0.3) / 0.7);
      h.pressure *= 1 - kFlutterPressure * fluttered * shut;
      h.width *= 1 - kFlutterWidth * fluttered * shut;
      h.nudge += kFlutterNudge * fluttered;   // or a cut note may come back as another
      h.rush *= 1 + fluttered;
      h.hiss *= 1 + fluttered;
      roll += flutter.rate * (1 + kUnevenFlutter * faster) / rate;
      roll -= std::floor(roll);
    }
    if (puff > 0 && time < 0.4) {
      const double more = 1 + kPuff * puff * std::exp(-time / 0.045);
      h.rush *= more;
      h.hiss *= more;
    }

    if (stopping >= 0) {
      // The lips close as the breath falls. With the breath alone the note holds
      // on, then drops out, and sags too far in pitch.
      const double x = std::min(stopping / stopTime, 1.0);
      h.pressure *= 1 - kBreathLost * x;
      h.width *= 0.5 + 0.5 * std::cos(kPi * x);   // 0 at the end: nothing drives the air column
    }

    time += 1 / rate;
    if (stopping >= 0) stopping += 1 / rate;
    if (left > 0) {
      const double k = 1.0 / left--;
      for (auto v : {&Hold::pressure, &Hold::distance, &Hold::thickness, &Hold::offset, &Hold::width, &Hold::cover, &Hold::rush, &Hold::hiss})
        now.*v += (goal.*v - now.*v) * k;
    }
    return h;
  }

 private:
  // High notes swing less in breath and more in the lips' cover: the player's
  // loudness swings less there, and the notes keep their footing.
  Swing swingFor(double loudness) const {
    const Between mix(loudness);
    const Swing &a = kVibrato[mix.row], &b = kVibrato[mix.row + 1];
    const double high = std::clamp((air->midi - 80) / 16.0, 0.0, 1.0);
    return {mix(a.pressure, b.pressure) * (1 - 0.45 * high), mix(a.width, b.width) * (1 - 0.3 * high), mix(a.cover, b.cover) * (1 + 0.4 * high)};
  }

  static constexpr double kWanderHz = 6;
  static constexpr double kUnevenHz = 2, kUnevenRate = 0.05, kUnevenDepth = 0.15;   // vibrato, rms, as fractions
  static constexpr double kFlutterPressure = 0.6, kFlutterWidth = 0.9, kUnevenFlutter = 0.08, kFlutterNudge = 0.5;
  static constexpr double kPuff = 5;
  static constexpr double kLeastNudge = 1.3;
  static constexpr double kBreathedRise = 0.02, kBreathedOpens = 0.16, kBreathedClosed = 0.4;   // s, s, a fraction
  static constexpr double kBreathLost = 0.85;   // by the end of a note, a fraction
  const AirColumn* air = nullptr;
  Hold now, goal;
  Tongue tongue{};    // pressure, distance and thickness as logarithms
  Random random;
  Drift breath, lips, unevenRate, unevenDepth;
  Vibrato vibrato;
  Swing swingSize{};
  double phase = 0;
  Flutter flutter;
  double roll = 0, puff = 0, overblow = 0;
  int left = 0;
  double rate = 5512.5, f = 440, time = 0, stopping = -1, stopTime = 0.1, sinceSlur = -1, leap = 0, amount = 1, wander = 0;
};

}  // namespace flute
