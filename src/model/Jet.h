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
#include "Simd.h"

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
  void kick(double v) { columns[on].x[0] = v; }
  void setRatio(double r) { columns[on].ratio = r; }
  // The fingers move: this air column takes over from the one sounding, over
  // `seconds`, while the jet blows on. It starts at rest. During a change
  // another has to wait: see `changing`.
  void change(const AirColumn& column, double ratio, double seconds);
  bool changing() const { return fade < 1; }
  void setNoise(double n) { noise = n; }
  void setNudge(double hz) { nudgeStep = 2 * kPi * hz / rate; }   // the note, for Hold::nudge

  // One step, ending with these settings. `radiated` gets stepSize() samples:
  // the sound's source, as a velocity at the hole (m/s). If given, `hole` gets the velocity there and
  // `open` what leaves by the open holes and the foot.
  void run(const Hold& to, double* radiated, double* hole = nullptr, double* open = nullptr);

  // Kinetic energy of a kind, for telling when it has rung out.
  double energy() const;

 private:
  static constexpr int kMost = 512;       // samples of delay and half a kernel: 256 at C4, 176.4 kHz
  static constexpr int kLanes = 4, kSlots = (kMaxModes + kLanes - 1) / kLanes * kLanes;

  // What a sample needs from the settings.
  struct Drive { double delay = 0, bend = 0, push = 0, aim = 0, nudge = 0, rush = 0, hiss = 0, edge = 0; };
  Drive driveFor(const Hold& h) const;
  struct Column;
  void tune(Column& c, double cover);
  void shapeKernel(const Hold& h);
  double arriving(std::int64_t centre) const;

  double rate = 176400, noise = 0, nudgeStep = 0;
  int step = kStep;

  // An air column. Each resonance moves one sample at a time exactly, for a
  // pressure held over the sample.
  using Bank = std::array<float, kSlots>;
  struct Column {
    void begin(const AirColumn& column, double ratio);
    void anchor(double cover, double rate);
    struct Sound { double hole, radiated, open; };
    Sound step(float pressure);
    alignas(16) Bank xx{}, xz{}, xp{}, zx{}, zz{}, zp{}, x{}, z{}, outX{}, outZ{}, openX{}, openZ{};
    const AirColumn* air = nullptr;
    int slots = 0;
    double ratio = 1, tunedCover = 1e9, tunedRatio = 0;
    // Where the resonances were last worked out in full. From there, small moves are small turns.
    double anchorCover = 1e9, anchorRatio = 1, mostBend = 0;
    alignas(16) Bank bend{}, turn{}, decay{}, cosine{}, sine{}, shrink{}, slant{}, lean{}, pushX{}, pushZ{};
  };
  // The one sounding, and the one before it. Each radiates its own vibration
  // through its own holes; feeding one with the other's gives spikes.
  Column columns[2];
  int on = 0;
  double fade = 1, fadeStep = 0;          // how far the one sounding has taken over

  std::array<float, 2 * kMost> past{};    // the hole's velocity, twice over so that it is always contiguous
  std::int64_t now = 0;                           // samples since the start
  std::array<float, kMost + 8> kernel{};
  int half = 0;
  std::int64_t lastCentre = -1;
  double lastArrived = 0;

  Drive drive;
  double velocity = 0, pushed = 0, nudgePhase = 0;
  // The jet's own sound at the edge: how sharply it switches there, against its push on the
  // air column, and the corner of its two high-passes. Fitted with Hold::edge.
  static constexpr double kEdgeSharpness = 4.5, kEdgeHz = 1830;
  double edgeKeep = 0, edge1 = 0, edge2 = 0, flipped = 0;
  bool first = true;
  Random random;
  // Breath noise, both made from one white noise: the hiss is its running mean,
  // the rush what is left of it around 500 Hz to 1 kHz.
  std::array<double, 16> puffs{};
  int puffCount = 12, puffAt = 0;
  double puffSum = 0;
  double rushKeep = 0, rushScale = 1, rush1 = 0, rush2 = 0, rushLow = 0, rushLowKeep = 0;
};

}  // namespace flute
