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
  void setOvertones(double v) { note.setOvertones(v); }
  void setUnsteadiness(double wander, double noise) { note.setWander(wander); jet.setNoise(noise); }
  // 0 to 1, see holdFor; from the next moveTo or slur. seconds: since the last call. A quick jump is
  // aimed at the harmonic it goes to, as a player would; in a slow slide each one holds on until the next takes over.
  void setOverblow(double v, double seconds = 1);
  void setVibrato(const Vibrato& v) { note.setVibrato(v); }
  void setFlutter(const Flutter& v) { note.setFlutter(v); }
  void stop(double seconds) { note.stop(seconds); }
  bool blowing() const { return note.blowing(); }
  // False once a stopped note has rung out, and before the first.
  bool sounding() const { return alive; }

  // Pressure at 1.5 m, Pa: `whole`, what goes out on average over all directions. If given, also what comes
  // from the hole at the lips and from the open holes, for the microphones (Mics.h).
  void render(float* whole, int frames) { render(whole, nullptr, nullptr, frames); }
  void render(float* whole, float* lips, float* open, int frames);
  // How far the open holes are from the lips, m.
  double holesAt() const { return kAirColumns[fingered - kLowestNote].holesAt; }

 private:
  static constexpr int kHistory = 256;          // more than 2 x kReach x kMostTimes + 1
  const Radiation* radiation = nullptr;
  Note note;
  Jet jet;
  double ratio = 1;
  int ratioSteps = 0;
  double overblow = 0, behind = 0, near = 0, cameFrom = 1;   // `behind` and `near` follow it, slowly and quickly; cameFrom: the harmonic it was last settled on
  double jumped = 0;                  // how far it has got ahead since then
  int fingered = 72;
  int waiting = 0;                              //  a note to slur to once the fingers are free
  double waitingLoudness = 0, waitingRatio = 1;
  double ratioGoal = 1;
  bool alive = false;
  static constexpr int kSounds = 3;             // whole, lips, open
  std::array<std::array<double, Jet::kStep>, kSounds> source{};      // the jet's last step, and how much of it is used
  int used = 0, made = 0;
  std::array<std::array<float, 2 * kHistory>, kSounds> past{};
  int at = 0;
  struct HighPass { double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, s1 = 0, s2 = 0; double process(double x); };
  HighPass rumble[kSounds][2];
};

}  // namespace flute
