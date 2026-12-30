// What the player does: how to blow each note at a loudness, how a note is
// started and stopped, and how steadily it is held. Follows
// instrument-research's flute_play.py; its numbers are in Tables.h.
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
inline Hold holdFor(const AirColumn& column, double loudness, double ratio = 1) {
  const double f = nominalHz(column.midi), x = std::log2(f / 523.25);
  const Between mix(loudness);
  const auto at = [&](Line Settings::* s) {
    const Line &a = kSettings[mix.row].*s, &b = kSettings[mix.row + 1].*s;
    return mix(a.atC5 + a.perOctave * x, b.atC5 + b.perOctave * x);
  };
  Hold h;
  h.pressure = 0.8 * f * std::exp(at(&Settings::pressure)) * ratio * ratio;
  h.distance = (1.8 + 100 / std::sqrt(f)) * 1e-3 * std::exp(at(&Settings::distance)) * column.distance;
  h.thickness = 0.8e-3 * std::pow(262 / f, 0.25) * std::exp(at(&Settings::thickness)) * column.thickness;
  h.offset = std::min(std::exp(at(&Settings::offset)), 1.4);
  h.width = std::clamp(at(&Settings::width), 0.12, 1.0);
  h.cover = std::clamp(at(&Settings::cover), -0.6, 1.2);
  return h;
}

// The player's tuning: a ratio for `start` and `moveTo` that puts a note in tune.
// steady: 1 = at every loudness; 0 = at mf only, and flat when soft and sharp
// when loud, as a flute does by itself.
inline double inTune(int midi, double loudness, double steady) {
  const double* drift = kDrift[midi - kLowestNote];
  const Between mix(loudness);
  const double off = mix(drift[mix.row], drift[mix.row + 1]);
  return std::exp2(-(drift[1] + steady * (off - drift[1])) / 1200);
}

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

// How a note is begun and held. The defaults are a machine's: nothing random.
struct Style {
  double tongue = 1;      // 0 breathed, 1 as the research starts notes
  double wander = 0;      // slow unsteadiness: 1 as measured on the Iowa flute
  double noise = 0;       // breath noise in the jet: 1 as in the research
};

// Pressure while it rises: the jet's speed goes as its root, so this is the square
// of a smooth speed. A straight line makes a puff at the start.
inline double risen(double x) {
  const double v = 0.5 - 0.5 * std::cos(kPi * std::clamp(x, 0.0, 1.0));
  return v * v;
}

// One note in time. `next` gives the settings at each step of the control rate.
class Note {
 public:
  void setRate(double controlRate) { rate = controlRate; }

  void start(const AirColumn& column, double loudness, double ratio, const Style& style, std::uint32_t seed) {
    air = &column;
    f = nominalHz(column.midi) * ratio;
    goal = now = holdFor(column, loudness, ratio);
    left = 0;
    time = 0;
    stopping = -1;
    wander = style.wander;
    random.seed(seed);
    breath.start(kWanderHz, rate, random);
    lips.start(kWanderHz, rate, random);

    const double x = std::log2(nominalHz(column.midi) / 523.25);
    const Between mix(loudness);
    if (column.midi <= kLastLowTongue) {
      const Tongue &a = kTongueLow[mix.row], &b = kTongueLow[mix.row + 1];
      tongue = {mix(std::log1p(a.pressure), std::log1p(b.pressure)), mix(std::log(a.distance), std::log(b.distance)),
                mix(std::log(a.thickness), std::log(b.thickness)), mix(a.held, b.held), mix(a.rise, b.rise)};
    } else {
      const double more = std::clamp(1 + kTonguePerOctave * std::max(x, 0.0) + 2 * kTongueLoud * (loudness - 0.5), 0.0, 2.0);
      const Tongue& t = kTongueHigh;
      tongue = {more * std::log1p(t.pressure), more * std::log(t.distance), more * std::log(t.thickness), t.held, t.rise};
    }
    amount = style.tongue;
  }

  // A new loudness or pitch while it sounds, reached over `seconds`.
  void moveTo(double loudness, double ratio, double seconds) {
    goal = holdFor(*air, loudness, ratio);
    left = std::max(static_cast<int>(std::lround(seconds * rate)), 1);
  }
  void setWander(double w) { wander = w; }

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
    // Breathed, the pressure comes up in a straight line over 30 ms, as in the research.
    if (amount > 0) h.pressure *= risen(time * f / tongue.rise);
    else h.pressure *= std::min(time / 0.03, 1.0);
    const double b = breath.next(random), l = lips.next(random);
    h.pressure *= std::max(0.0, 1 + wander * kWanderPressure * b);
    h.width = std::clamp(h.width * (1 + wander * kWanderWidth * l), 0.1, 1.0);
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
      for (auto v : {&Hold::pressure, &Hold::distance, &Hold::thickness, &Hold::offset, &Hold::width, &Hold::cover})
        now.*v += (goal.*v - now.*v) * k;
    }
    return h;
  }

 private:
  static constexpr double kWanderHz = 6;
  static constexpr double kBreathLost = 0.85;   // by the end of a note, a fraction
  const AirColumn* air = nullptr;
  Hold now, goal;
  Tongue tongue{};    // pressure, distance and thickness as logarithms
  Random random;
  Drift breath, lips;
  int left = 0;
  double rate = 5512.5, f = 440, time = 0, stopping = -1, stopTime = 0.1, amount = 1, wander = 0;
};

}  // namespace flute
