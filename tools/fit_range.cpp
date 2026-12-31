// Fits how a note is held at one loudness (tools/range.json) to the Iowa flute:
//   fit_range mf passes [seed]     from the repo's root; prints the rows for range.json
// By hand, not part of the build:
//   g++ -O3 -std=c++20 tools/fit_range.cpp src/model/*.cpp -o build/fit_range
//
// Each of the curves' points is fitted in turn on the five notes around it: their
// harmonics, smoothed over neighbouring notes, and a level that runs smoothly
// over the range (tests/reference/targets.csv). A note must also hold its pitch
// with 15 % less and more breath, or it would sit on the edge of another. Pitch
// itself is free: the player tunes every note (inTune). Then run tools/tables.py.
#include <array>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "../src/model/Flute.h"

using namespace flute;

static constexpr double kRate = 44100, kLouder = 1.5;   // dB: the model's scale over the targets'
static constexpr int kHarmonics = 8;

struct Tone { double level = -99, h[kHarmonics] = {}; bool right = false; };
struct Aim { double level = 0, h[kHarmonics] = {}; };

static double amplitude(const float* x, int n, double hz) {
  std::complex<double> sum = 0, turn = 1;
  const auto step = std::polar(1.0, -2 * kPi * hz / kRate);
  for (int i = 0; i < n; ++i, turn *= step) sum += static_cast<double>(x[i]) * (0.5 - 0.5 * std::cos(2 * kPi * i / n)) * turn;
  return std::abs(sum) * 4 / n;
}

static Tone hear(const float* x, int n, double expected) {
  Tone t;
  double best = -1, hz = expected, all = 0;
  const auto look = [&](double from, double to, double step) {
    const double middle = hz;
    for (double c = from; c <= to; c += step) {
      const double f = middle * std::exp2(c / 1200), a = amplitude(x, n, f) + 0.7 * amplitude(x, n, 2 * f);
      if (a > best) { best = a; hz = f; }
    }
  };
  look(-110, 110, 6);
  look(-4, 4, 1);
  for (int i = 0; i < n; ++i) all += static_cast<double>(x[i]) * x[i] / n;
  double sum = 0, most = 0;
  for (int k = 0; k < kHarmonics; ++k) {
    t.h[k] = (k + 1) * hz < 0.45 * kRate ? amplitude(x, n, (k + 1) * hz) : 0;
    sum += t.h[k] * t.h[k] / 2;
    most = std::max(most, t.h[k]);
  }
  for (double& h : t.h) h = std::max(20 * std::log10(h / most + 1e-9), -45.0);
  t.level = 20 * std::log10(std::sqrt(sum) / 20e-6 + 1e-9);
  t.right = sum > 0.8 * all && t.h[0] > -30;
  return t;
}

static std::map<int, Aim> aimsFor(const std::string& loudness) {
  std::map<int, Aim> raw, out;
  std::ifstream in("tests/reference/targets.csv");
  for (std::string line; std::getline(in, line);) {
    std::stringstream s(line);
    std::vector<std::string> cell;
    for (std::string c; std::getline(s, c, ',');) cell.push_back(c);
    if (cell.size() < 13 || cell[1] != loudness) continue;
    Aim a;
    a.level = std::stod(cell[3]);
    for (int k = 0; k < kHarmonics; ++k) a.h[k] = std::max(std::stod(cell[static_cast<std::size_t>(5 + k)]), -45.0);
    raw[std::stoi(cell[0])] = a;
  }
  for (int m = kLowestNote; m <= kHighestNote; ++m) {   // a bell curve over the notes around: harmonics narrow, level wide
    Aim a;
    double w = 0, wide = 0;
    for (const auto& [n, r] : raw) {
      const double v = std::exp(-0.5 * std::pow((n - m) / 1.2, 2)), u = std::exp(-0.5 * std::pow((n - m) / 5.0, 2));
      for (int k = 0; k < kHarmonics; ++k) a.h[k] += v * r.h[k];
      a.level += u * r.level;
      w += v;
      wide += u;
    }
    for (double& h : a.h) h /= w;
    a.level = a.level / wide + kLouder;
    const double top = *std::max_element(a.h, a.h + kHarmonics);
    for (double& h : a.h) h -= top;
    out[m] = a;
  }
  return out;
}

int main(int argc, char** argv) {
  if (argc < 3) { std::puts("fit_range pp|mf|ff passes [seed]"); return 1; }
  const std::string name = argv[1];
  const int row = name == "pp" ? 0 : name == "mf" ? 1 : 2, passes = std::atoi(argv[2]);
  const double loudness = row / 2.0;
  const auto aims = aimsFor(name);
  const Radiation radiation(kRate);
  Flute f;
  f.prepare(radiation);
  std::vector<float> x(static_cast<std::size_t>(0.75 * kRate));
  Range range;
  std::copy(&kRange[0][0], &kRange[0][0] + 3 * kRangePoints, &range[0][0]);

  const auto play = [&](int midi, double breath, double seconds) {
    const AirColumn& column = kAirColumns[midi - kLowestNote];
    Hold h = holdFor(column, loudness, 1, 0, range);
    h.pressure *= breath;
    Style style{1, 0, 1};
    style.hold = &h;
    f.start(midi, loudness, 1, style, static_cast<std::uint32_t>(midi));
    const int n = static_cast<int>(seconds * kRate), held = static_cast<int>(0.3 * kRate);
    f.render(x.data(), n);
    return hear(x.data() + n - held, held, nominalHz(midi));
  };
  const auto noteCost = [&](int midi, bool print) {
    static constexpr double weight[kHarmonics] = {1, 1.5, 1.5, 1, 0.7, 0.5, 0.3, 0.3};
    const Tone t = play(midi, 1, 0.75);
    if (!t.right) { if (print) std::printf("%d wrong\n", midi); return 25.0; }
    const Aim& aim = aims.at(midi);
    double sum = 0, all = 0;
    for (int k = 0; k < kHarmonics; ++k) { sum += weight[k] * std::abs(t.h[k] - aim.h[k]); all += weight[k]; }
    double cost = sum / all + 0.35 * std::abs(t.level - aim.level);
    int lost = 0;
    for (double breath : {0.85, 1.15}) {
      const Tone u = play(midi, breath, 0.55);
      if (!u.right) ++lost;
      else cost += 0.15 * std::max(0.0, std::abs(u.level - t.level) - 3);
    }
    if (print) {
      std::printf("%d tone %.1f level %+.1f%s |", midi, sum / all, t.level - aim.level, lost ? " EDGE" : "");
      for (int k = 0; k < kHarmonics; ++k) std::printf(" %+.0f", t.h[k] - aim.h[k]);
      std::puts("");
    }
    return cost + 4 * lost;
  };

  using Values = std::array<double, 5>;   // pressure to width; the cover sets the pitch, and stays
  static constexpr double Setting::* kParts[5] = {&Setting::pressure, &Setting::distance, &Setting::thickness, &Setting::offset, &Setting::width};
  const Values low{-0.9, -0.5, -0.6, -3, 0.2}, high{1.3, 0.5, 0.6, 0.33, 1};
  const auto put = [&](int j, const Values& v) { for (std::size_t k = 0; k < 5; ++k) range[row][j].*kParts[k] = v[k]; };
  const auto get = [&](int j) { Values v; for (std::size_t k = 0; k < 5; ++k) v[k] = range[row][j].*kParts[k]; return v; };

  std::mt19937 random(argc > 3 ? static_cast<unsigned>(std::atoi(argv[3])) : 1);
  std::uniform_real_distribution<double> uniform(0, 1);
  std::normal_distribution<double> normal;
  for (int pass = 0; pass < passes; ++pass) {
    const double smooth = pass == 0 ? 1.5 : 3;   // against a point standing out from its neighbours
    for (int step = 0; step < kRangePoints; ++step) {
      const int j = pass % 2 ? kRangePoints - 1 - step : step;
      std::vector<int> around;
      for (double off : {-0.65, -0.33, 0.0, 0.33, 0.65}) {
        const int m = static_cast<int>(std::lround(kLowestNote + (j + off) * (kHighestNote - kLowestNote) / (kRangePoints - 1.0)));
        if (m >= kLowestNote && m <= kHighestNote && (around.empty() || around.back() != m)) around.push_back(m);
      }
      const auto cost = [&](const Values& v) {
        put(j, v);
        double sum = 0, bend = 0;
        for (int m : around) sum += noteCost(m, false);
        for (std::size_t k = 0; k < 5; ++k) {
          double middle = 0;
          int n = 0;
          for (int i : {j - 1, j + 1}) if (i >= 0 && i < kRangePoints) { middle += range[row][i].*kParts[k]; ++n; }
          bend += std::pow((v[k] - middle / n) / (high[k] - low[k]), 2);
        }
        return sum / static_cast<double>(around.size()) + smooth * bend * 10;
      };
      const int crowdSize = 14, rounds = pass == 0 ? 14 : 9;
      const double spread = pass == 0 ? 0.25 : 0.08;
      std::vector<Values> crowd;
      std::vector<double> costs;
      for (int i = 0; i < crowdSize; ++i) {
        Values v = i == 1 && j > 0 ? get(j - 1) : i == 2 && j + 1 < kRangePoints ? get(j + 1) : crowd.empty() ? get(j) : crowd[0];
        if (i > 2) for (std::size_t k = 0; k < 5; ++k) v[k] = std::clamp(v[k] + spread * (high[k] - low[k]) * normal(random), low[k], high[k]);
        crowd.push_back(v);
        costs.push_back(cost(v));
      }
      const auto best = [&] { return static_cast<std::size_t>(std::min_element(costs.begin(), costs.end()) - costs.begin()); };
      for (int round = 0; round < rounds; ++round) {
        const std::size_t b = best();
        for (std::size_t i = 0; i < crowd.size(); ++i) {
          const std::size_t p = random() % crowd.size(), q = random() % crowd.size();
          Values y = crowd[i];
          for (std::size_t k = 0; k < 5; ++k)
            if (uniform(random) < 0.8) y[k] = std::clamp(y[k] + 0.6 * (crowd[b][k] - y[k]) + 0.6 * (crowd[p][k] - crowd[q][k]) + 0.015 * (high[k] - low[k]) * normal(random), low[k], high[k]);
          const double c = cost(y);
          if (c <= costs[i]) { costs[i] = c; crowd[i] = y; }
        }
      }
      put(j, crowd[best()]);
      std::printf("pass %d point %d: %.2f\n", pass, j, costs[best()]);
      std::fflush(stdout);
    }
  }
  double sum = 0;
  for (int m = kLowestNote; m <= kHighestNote; ++m) sum += noteCost(m, true);
  std::printf("mean cost %.2f\n \"%s\": [\n", sum / (kHighestNote - kLowestNote + 1), name.c_str());
  for (int j = 0; j < kRangePoints; ++j) {
    const Setting& s = range[row][j];
    std::printf("  [%.4f, %.4f, %.4f, %.4f, %.4f, %.4f, %.3f, %.3f]%s\n", s.pressure, s.distance, s.thickness, s.offset, s.width, s.cover, s.rush, s.hiss, j + 1 < kRangePoints ? "," : "");
  }
  std::puts(" ]");
}
