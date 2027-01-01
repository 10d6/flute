// Finds lips of its own for a loud note that carries a second note a fifth or an octave below or above (kOwnLips in src/model/Player.h):
//   fit_lips 76      prints the note as it is, then the best settings found: pressure, distance, thickness, aim, width, as kOwnLips has them
// By hand, about two minutes on two cores; not part of the build:
//   g++ -O3 -fopenmp -std=c++20 tools/fit_lips.cpp src/model/*.cpp -o build/fit_lips
// What it prints is on top of the note's row in kOwnLips, if it has one: take that out first, or add the two.
//
// Each try plays the note from pp to ff on three random starts. It wants the tones halfway between the harmonics at least 27 dB down, a level and
// second harmonic like the notes around it (the targets below, for the loud upper-middle notes), and to move as little as it can.
// Then see that `alone` in tests/model_test.cpp passes.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "../src/model/Flute.h"

using namespace flute;
static constexpr double kRate = 48000, kLoud[4] = {0, 0.5, 0.75, 1}, kOctave[4] = {-18, -9, -7, -6}, kLevel[4] = {-14, 3.5, 3.5, 4}, kReach[5] = {0.3, 0.25, 0.35, 0.5, 0.4};

struct Try { double v[5] = {}, cost = 0, second[4] = {}, octave[4] = {}, level[4] = {}; };
static thread_local std::vector<float> x(static_cast<std::size_t>(1.05 * kRate));

static double amount(double hz, std::size_t from, int n) {
  double c = 0, s = 0;
  for (int i = 0; i < n; ++i) {
    const double w = 0.5 - 0.5 * std::cos(2 * kPi * i / n), a = 2 * kPi * hz * i / kRate;
    c += w * x[from + i] * std::cos(a);
    s += w * x[from + i] * std::sin(a);
  }
  return std::sqrt(c * c + s * s) + 1e-9;
}

// The strongest tone halfway between harmonics at any time in the note, dB against it.
static double second(double f) {
  double most = 1e-9;
  for (std::size_t o = 14400; o + 9600 <= x.size(); o += 12000) {
    const double top = std::max(amount(f, o, 9600), amount(2 * f, o, 9600));
    for (double k : {0.5, 1.5, 2.5})
      for (double cents = -60; cents <= 40; cents += 20) most = std::max(most, amount(k * f * std::exp2(cents / 1200), o, 9600) / top);
  }
  return 20 * std::log10(most);
}

static void score(Flute& f, int midi, Try& t, int seeds) {
  t.cost = 0;
  for (double v : t.v) t.cost += 4 * std::abs(v);
  for (int i = 0; i < 4; ++i) {
    const double loudness = kLoud[i], ratio = inTune(midi, loudness, 0.5), part = std::min(2 * loudness, 1.0);
    t.second[i] = -99, t.octave[i] = t.level[i] = 0;
    for (int k = 0; k < seeds; ++k) {
      Hold h = holdFor(kAirColumns[midi - kLowestNote], loudness, ratio);
      h.pressure *= std::exp(part * t.v[0]);
      h.distance *= std::exp(part * t.v[1]);
      h.thickness *= std::exp(part * t.v[2]);
      h.offset += part * t.v[3];
      h.width = std::clamp(h.width * std::exp(part * t.v[4]), 0.12, 1.0);
      Style s{k % 3 ? 1.0 : 0.4, 1, 1};
      s.hold = &h;
      s.vibrato.depth = k % 2 ? 0.7 : 1;
      f.start(midi, loudness, ratio, s, static_cast<std::uint32_t>(midi + 31 * k));
      f.render(x.data(), static_cast<int>(x.size()));
      t.second[i] = std::max(t.second[i], second(nominalHz(midi)));
      const double a = amount(nominalHz(midi), 24000, 16000), b = amount(2 * nominalHz(midi), 24000, 16000);
      t.level[i] += (20 * std::log10(std::max(a, b)) - 40) / seeds;
      t.octave[i] += 20 * std::log10(b / a) / seeds;
    }
    t.cost += 3 * std::max(t.second[i] + 27, 0.0) + 0.6 * std::abs(t.octave[i] - kOctave[i]) + std::abs(t.level[i] - kLevel[i]);
  }
}

int main(int argc, char** argv) {
  const int midi = argc > 1 ? std::atoi(argv[1]) : 0;
  if (midi < kLowestNote || midi > kHighestNote) return std::puts("fit_lips MIDI-NOTE"), 1;
  const Radiation radiation(kRate);
  std::vector<Try> all;
  const auto round = [&](const std::vector<Try>& from, int tries, double reach, std::uint32_t seed) {
#pragma omp parallel
    {
      Flute f;
      f.prepare(radiation);
      Random random;
#pragma omp for schedule(dynamic)
      for (int i = 0; i < tries; ++i) {
        random.seed(static_cast<std::uint32_t>(i) * 91 + seed);
        Try t = from[static_cast<std::size_t>(i) % from.size()];
        for (int k = 0; k < 5; ++k) t.v[k] += (2 * random.uniform() - 1) * kReach[k] * reach;
        score(f, midi, t, 3);
#pragma omp critical
        all.push_back(t);
      }
    }
    std::sort(all.begin(), all.end(), [](const Try& a, const Try& b) { return a.cost < b.cost; });
    all.resize(12);
  };
  round({Try{}}, 220, 1, 5);
  round(std::vector<Try>(all), 96, 0.3, 307);
  round(std::vector<Try>(all), 96, 0.12, 127);
  Flute f;
  f.prepare(radiation);
  all.insert(all.begin(), Try{});
  for (int i = 0; i < 5; ++i) {
    Try& t = all[static_cast<std::size_t>(i)];
    score(f, midi, t, 10);   // on ten starts, not three
    std::printf("{%d, %.3f, %.3f, %.3f, %.3f, %.3f}  cost %.0f | second note, octave, level (dB) at pp mf f ff:", midi, t.v[0], t.v[1], t.v[2], t.v[3], t.v[4], t.cost);
    for (int k = 0; k < 4; ++k) std::printf("  %.0f %.0f %.1f", t.second[k], t.octave[k], t.level[k]);
    std::puts(i ? "" : "  <- as it is");
  }
}
