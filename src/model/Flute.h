// One flute and its player, from the breath to the pressure 1.5 m away.
//
//   Note -> Jet and air column -> radiation, down to the output's rate
//           (at least 88.2 kHz)
//
// There is no filter for the open holes: each resonance of the air column
// carries what it adds to the radiated sound (Tables.h).
#pragma once

#include <array>
#include <vector>

#include "Jet.h"

namespace flute {

// From the source at the hole to the sound in the room: the pressure follows the
// source's rate of change, and the top octave rolls off, as in the research.
// It also takes the sound down to the output's rate. Shared by all players.
class Radiation {
 public:
  static constexpr double kLeastRate = 88000;   // of the jet: see docs/PLAN.md
  // One for each output rate, kept for as long as the program runs. Allocates.
  static const Radiation& at(double outputRate);
  explicit Radiation(double outputRate, double leastRate = kLeastRate);
  double outputRate() const { return rate; }
  int factor() const { return times; }          // the jet's rate over the output's
  int latency() const { return kReach; }        // in output samples
  const std::vector<float>& taps() const { return filter; }

  static constexpr int kReach = 20;             // output samples to each side
  static constexpr int kMostTimes = 4;

 private:
  double rate;
  int times;
  std::vector<float> filter;
};

class Flute {
 public:
  // `radiation` is shared and must outlive the flute. No other call allocates.
  void prepare(const Radiation& radiation);

  // From silence. midi, the fingering: kLowestNote to kHighestNote. loudness: 0 pp, 0.5 mf,
  // 1 ff. ratio: how far the pitch is from that note in equal temperament at A = 440.
  void start(int midi, double loudness, double ratio = 1, const Style& style = {}, std::uint32_t seed = 1);
  // While it sounds: the fingers go to another note and the jet blows on.
  void slurTo(int midi, double loudness, double ratio = 1);
  static constexpr double kFingers = 0.012;   // s, as in the research
  // While it sounds: reached over `seconds`. During a slur the lips finish that first.
  void moveTo(double loudness, double ratio, double seconds);
  void setUnsteadiness(double wander, double noise) { note.setWander(wander); jet.setNoise(noise); }
  void setHarmonic(int h) { harmonic = h; }   // from the next slur on
  void setVibrato(const Vibrato& v) { note.setVibrato(v); }
  void setFlutter(const Flutter& v) { note.setFlutter(v); }
  void stop(double seconds) { note.stop(seconds); }
  bool blowing() const { return note.blowing(); }
  // False once a stopped note has rung out, and before the first.
  bool sounding() const { return alive; }

  // Pressure at 1.5 m, Pa.
  void render(float* out, int frames);

 private:
  static constexpr int kHistory = 256;          // more than 2 x kReach x kMostTimes + 1
  const Radiation* radiation = nullptr;
  Note note;
  Jet jet;
  double ratio = 1;
  int ratioSteps = 0;
  // The air column for a note, and how far to scale it. Overblown, it is a lower
  // note's, and the note one of its harmonics.
  struct Fingered { const AirColumn* column; double scale; };
  Fingered finger(int midi) const;
  int harmonic = 1;
  double scale = 1;
  int waiting = 0;                              //  a note to slur to once the fingers are free
  double waitingLoudness = 0, waitingRatio = 1;
  double ratioGoal = 1;
  bool alive = false;
  std::array<double, Jet::kStep> source{};      // the jet's last step, and how much of it is used
  int used = 0, made = 0;
  std::array<float, 2 * kHistory> past{};
  int at = 0;
  struct HighPass { double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, s1 = 0, s2 = 0; double process(double x); };
  HighPass rumble[2];
};

}  // namespace flute
