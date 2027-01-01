// Looks inside the model, without synthkit:
//   probe speed [seconds]       ns per sample at 48 kHz for five notes: plain, and as played (vibrato, wander, breath, overtones and mics on)
//   probe edge                  how near each note is to falling silent: dB it loses when the lips aim a little higher or lower, or move closer or back
// By hand, not part of the build:
//   g++ -O3 -std=c++20 -Isrc/model tools/probe.cpp src/model/*.cpp -o build/probe
// For an older version, give its folders instead: -I/tmp/old/src/model and /tmp/old/src/model/*.cpp.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "Flute.h"
#include "Mics.h"

using namespace flute;
static constexpr double kRate = 48000;

static double cost(const Radiation& radiation, int midi, bool played, double seconds) {
  Flute f;
  Mics mics;
  f.prepare(radiation);
  mics.prepare(kRate);
  Style s{1, 0, 0};
  if (played) s.wander = s.noise = s.overtones = s.lead = 1, s.vibrato.depth = 0.7;
  f.start(midi, 0.8, 1, s, 1);
  float whole[32], lips[32], open[32], a[32], b[32];
  for (int i = 0; i < 800; ++i) f.render(whole, lips, open, 32);
  const int blocks = static_cast<int>(seconds * kRate / 32);
  const auto t = std::chrono::steady_clock::now();
  for (int i = 0; i < blocks; ++i) {
    f.moveTo(0.8, 1, 32 / kRate);
    f.render(whole, lips, open, 32);
    if (played) {
      mics.place(View(Place{-30 + i * 0.0001}), f.holesAt());
      mics.process(lips, open, a, b, 32);
    }
  }
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count() / (blocks * 32.0) * 1e9;
}

static void speed(double seconds) {
  const Radiation radiation(kRate);
  double sum = 0;
  for (int midi : {60, 67, 74, 84, 93}) {
    double plain = 1e9, played = 1e9;
    for (int i = 0; i < 5; ++i) plain = std::min(plain, cost(radiation, midi, false, seconds)), played = std::min(played, cost(radiation, midi, true, seconds));
    std::printf("note %d: plain %.0f, as played %.0f ns\n", midi, plain, played);
    sum += played / 5;
  }
  std::printf("as played: %.0f ns a sample, %.0f x real time\n", sum, 1e9 / kRate / sum);
}

static void edge() {
  const Radiation radiation(kRate);
  Flute f;
  f.prepare(radiation);
  std::vector<float> x(static_cast<std::size_t>(0.9 * kRate));
  const auto level = [&](int midi, double loudness, double aim, double closer) {
    const double ratio = inTune(midi, loudness, 0.5);
    Hold h = holdFor(kAirColumns[midi - kLowestNote], loudness, ratio);
    h.offset += aim;
    h.distance *= std::exp(closer);
    Style s;
    s.hold = &h;
    f.start(midi, loudness, ratio, s, 1);
    f.render(x.data(), static_cast<int>(x.size()));
    double sum = 0;
    const std::size_t from = static_cast<std::size_t>(0.6 * kRate);
    for (std::size_t i = from; i < x.size(); ++i) sum += static_cast<double>(x[i]) * x[i];
    return 10 * std::log10(sum / static_cast<double>(x.size() - from) + 1e-12);
  };
  const double aims[] = {-0.2, -0.1, 0.1, 0.2}, moves[] = {-0.06, -0.04, -0.02, 0.02, 0.04, 0.06};
  std::puts("dB against the note as it is. Aim, in jet widths: -.2 -.1 .1 .2 | distance: -6 -4 -2 +2 +4 +6 %");
  for (double loudness : {0.0, 0.5, 1.0})
    for (int midi = 59; midi <= 96; ++midi) {
      const double plain = level(midi, loudness, 0, 0);
      std::printf("%s %d ", loudness == 0 ? "pp" : loudness < 1 ? "mf" : "ff", midi);
      for (double a : aims) std::printf(" %5.1f", level(midi, loudness, a, 0) - plain);
      std::printf(" |");
      for (double d : moves) std::printf(" %5.1f", level(midi, loudness, 0, d) - plain);
      std::puts("");
    }
}

int main(int argc, char** argv) {
  if (argc > 1 && !std::strcmp(argv[1], "speed")) return speed(argc > 2 ? std::atof(argv[2]) : 4), 0;
  if (argc > 1 && !std::strcmp(argv[1], "edge")) return edge(), 0;
  std::puts("probe speed [seconds] | probe edge");
  return 1;
}
