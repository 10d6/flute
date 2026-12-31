// Fits the tongued start (STARTS in tools/tables.py) at one loudness:
//   fit_starts 0.5 59 61 63 65 68 72 75 79 83 88 92 96
// By hand, about 5 to 10 minutes a loudness; not part of the build:
//   g++ -O3 -std=c++20 tools/fit_starts.cpp src/model/*.cpp -o build/fit_starts
//
// A start should neither squeak (be louder than its note) nor miss, and arrive
// after a certain number of periods, from soft to hard tonguing, with wander
// and breath noise on.
#include <array>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

#include "../src/model/Flute.h"

using namespace flute;

struct Start { double over = -99, settled = 0; bool right = false; };   // dB, ms

static Start look(const std::vector<float>& x, double rate, double hz) {
  const int size = static_cast<int>(x.size()), hop = static_cast<int>(rate * 0.005), w = static_cast<int>(rate * 0.02);
  const int wide = std::max(w, static_cast<int>(4 * rate / hz)), n = (size - wide) / hop, from = static_cast<int>(n * 0.72);
  std::vector<double> level, own;
  for (int i = 0; i < n; ++i) {
    double sum = 0;
    for (int k = 0; k < w; ++k) sum += static_cast<double>(x[i * hop + k]) * x[i * hop + k];
    std::complex<double> c = 0, turn = 1;
    const auto step = std::polar(1.0, -2 * kPi * hz / rate);
    for (int k = 0; k < wide; ++k, turn *= step) c += static_cast<double>(x[i * hop + k]) * turn * (0.5 - 0.5 * std::cos(2 * kPi * k / wide));
    level.push_back(std::sqrt(sum / w));
    own.push_back(std::abs(c) * 4 / wide);
  }
  const auto held = [&](std::vector<double> v) {
    v.erase(v.begin(), v.begin() + from);
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
  };
  const double l = held(level), o = held(own);
  Start s;
  s.right = o > 0.15 * l;
  for (int i = 0; i < from; ++i) {
    const double a = 20 * std::log10(level[i] / l + 1e-9), b = 20 * std::log10(own[i] / o + 1e-9);
    s.over = std::max(s.over, a);
    if (a < -6 || a > 4 || b < -7) s.settled = (i + 1) * 5;
  }
  return s;
}

int main(int argc, char** argv) {
  if (argc < 3) { std::puts("fit_starts loudness note [note ...]"); return 1; }
  constexpr double rate = 48000;
  constexpr int kSettings = 7, kCrowd = 16, kRounds = 22;
  using Values = std::array<double, kSettings>;   // in the order of Tongue
  const double loudness = std::atof(argv[1]);
  const Radiation radiation(rate);
  Flute f;
  f.prepare(radiation);
  std::vector<float> x(static_cast<std::size_t>(rate * 0.65));

  const auto cost = [&](const Values& v, int seeds, std::uint32_t base, bool print) {
    const Tongue shape{v[0], v[1], v[2], v[3], v[4], v[5], v[6]};
    double sum = 0, settled = 0;
    int all = 0, squeaks = 0, wrong = 0;
    for (int a = 2; a < argc; ++a)
      for (double tongue : {0.3, 1.0, 1.6})
        for (int s = 0; s < seeds; ++s) {
          const int midi = std::atoi(argv[a]);
          Style style{tongue, 1, 1};
          style.shape = &shape;
          f.start(midi, loudness, inTune(midi, loudness, 0.5), style, base + static_cast<std::uint32_t>(s * 77 + midi * 5));
          f.render(x.data(), static_cast<int>(x.size()));
          const Start q = look(x, rate, nominalHz(midi));
          const double want = (tongue < 0.5 ? 40 : tongue < 1.2 ? 22 : 14) * std::exp2(std::max(midi - 84, 0) / 12.0 * 0.8);
          const double off = std::log(std::max(q.settled * nominalHz(midi) / 1000, 3.0) / want);
          sum += (off > 0 ? 0.8 : 0.5) * std::max(0.0, std::abs(off) - 0.15) + 0.35 * std::max(0.0, q.over - 1.5) + (q.right ? 0 : 4);
          ++all;
          squeaks += q.over > 4.5;
          wrong += !q.right;
          settled += q.settled;
        }
    if (print) std::printf("fresh starts: %d squeak, %d wrong of %d; there after %.0f ms\n", squeaks, wrong, all, settled / all);
    return sum / all;
  };

  const Values low{-0.4, 0.8, 0.7, 8, 3, 0, 3}, high{0.8, 1.4, 1.5, 110, 25, 1.2, 25};
  std::mt19937 random(1);
  std::uniform_real_distribution<double> uniform(0, 1);
  std::normal_distribution<double> normal;
  std::vector<Values> crowd(kCrowd);
  std::vector<double> costs(kCrowd);
  for (int i = 0; i < kCrowd; ++i) {
    for (int k = 0; k < kSettings; ++k) crowd[i][k] = low[k] + (high[k] - low[k]) * uniform(random);
    if (i == 0) { const Tongue& t = kTongue[1]; crowd[0] = {t.pressure, t.distance, t.thickness, t.held, t.rise, t.nudge, t.nudgePeriods}; }
    costs[i] = cost(crowd[i], 2, 11, false);
  }
  const auto best = [&] { return static_cast<int>(std::min_element(costs.begin(), costs.end()) - costs.begin()); };
  for (int round = 0; round < kRounds; ++round) {
    const int b = best();
    for (int i = 0; i < kCrowd; ++i) {
      const auto p = random() % kCrowd, q = random() % kCrowd;
      Values y = crowd[i];
      for (int k = 0; k < kSettings; ++k)
        if (uniform(random) < 0.8)
          y[k] = std::clamp(y[k] + 0.6 * (crowd[b][k] - y[k]) + 0.6 * (crowd[p][k] - crowd[q][k]) + 0.02 * (high[k] - low[k]) * normal(random), low[k], high[k]);
      const double c = cost(y, 2, 11, false);
      if (c <= costs[i]) { costs[i] = c; crowd[i] = y; }
    }
  }
  std::printf("loudness %.2f, cost %.3f:", loudness, costs[best()]);
  for (double v : crowd[best()]) std::printf(" %.3f", v);
  std::puts("");
  cost(crowd[best()], 8, 900, true);
}
