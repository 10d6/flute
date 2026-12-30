// The oscillation: a jet of air blown across the hole, and the air column it
// drives. The sound at the hole bends the jet where it leaves the lips. The
// bend grows as it travels, arrives late, and swings the jet across the edge;
// that pushes the air column. The delay picks the resonance that sounds.
//
// The model of Terrien et al. (arXiv:1402.3143) with one addition from the
// research: a jet doesn't amplify high frequencies, here a smoothing of what
// arrives (instrument-research, flute_jet.py).
#pragma once

#include <array>

#include "Player.h"

namespace flute {

class Jet {
 public:
  // Settings change smoothly between the ends of a step of this many samples at
  // 176.4 kHz, half as many at half that rate.
  static constexpr int kStep = 32;

  void setRate(double rate);
  double sampleRate() const { return rate; }
  int stepSize() const { return step; }

  // At rest, on this fingering.
  void start(const AirColumn& column, const Hold& hold, double ratio, std::uint32_t seed);
  // Sets the first resonance going, m/s. For tests: with no breath noise, a note
  // starts from almost nothing, and rounding decides when.
  void kick(double v) { x[0] = v; }
  void setRatio(double r) { ratio = r; }
  void setNoise(double n) { noise = n; }

  // One step, ending with these settings. `radiated` gets stepSize() samples:
  // the sound's source, as a velocity at the hole (m/s). `hole`, if given, the velocity there.
  void run(const Hold& to, double* radiated, double* hole = nullptr);

  // Kinetic energy of a kind, for telling when it has rung out.
  double energy() const;

 private:
  static constexpr int kMost = 512;       // samples of delay and half a kernel: 256 at C4, 176.4 kHz
  static constexpr int kLanes = 4, kSlots = (kMaxModes + kLanes - 1) / kLanes * kLanes;

  // What a sample needs from the settings.
  struct Drive { double delay = 0, bend = 0, edge = 0, push = 0, aim = 0, shake = 0; };
  Drive driveFor(const Hold& h) const;
  void tune(double cover);
  void shapeKernel(const Hold& h);
  double arriving(std::int64_t centre) const;

  double rate = 176400, ratio = 1, noise = 0;
  int step = kStep;
  const AirColumn* air = nullptr;
  int slots = 0;

  // Each resonance moves one sample at a time exactly, for a pressure held over the sample.
  using Bank = std::array<double, kSlots>;
  alignas(16) Bank xx{}, xz{}, xp{}, zx{}, zz{}, zp{}, x{}, z{}, outX{}, outZ{};
  double tunedCover = 1e9, tunedRatio = 0;

  std::array<float, 2 * kMost> past{};    // the hole's velocity, twice over so that it is always contiguous
  std::int64_t now = 0;                           // samples since the start
  std::array<float, kMost> kernel{};
  int half = 0;
  std::int64_t lastCentre = -1;
  double lastArrived = 0;

  Drive drive;
  double velocity = 0, pushed = 0;
  bool first = true;
  Random random;
  std::array<double, 16> puffs{};         // breath noise: a running mean of white noise
  int puffCount = 12, puffAt = 0;
  double puffSum = 0;
};

}  // namespace flute
