#include "Flute.h"

#include <atomic>

namespace flute {

static constexpr double kDistance = 1.5;    // m, where the sound is heard
static constexpr double kRumbleHz = 80;
static constexpr double kFirmly = 3.5;       // a jump is helped along more than a slur
static constexpr double kJump = 0.06;       // of overblow, ahead of itself 60 ms ago; twice that is a whole one
static constexpr double kBack = 0.08;       // overblow: the jet is as good as back

Radiation::Radiation(double outputRate, double leastRate) : rate(outputRate) {
  times = std::clamp(static_cast<int>(std::ceil(leastRate / outputRate - 1e-6)), 1, kMostTimes);
  const double fast = rate * times;
  const int reach = kReach * times;
  filter.assign(static_cast<std::size_t>(2 * reach + 1), 0.f);
  const double scale = kAirDensity * kHoleArea / (4 * kPi * kDistance);
  // The response: 2 pi j f, less at the top, and nothing above half the output's rate.
  const double top = rate / 2, fade = 0.84 * top;
  const int points = 4000;
  for (int n = 1; n <= reach; ++n) {
    double sum = 0;
    for (int i = 0; i < points; ++i) {
      const double f = (i + 0.5) / points * top;
      double gain = 2 * kPi * f / (1 + std::pow(f / 12000, 6));
      if (f > fade) gain *= 0.5 + 0.5 * std::cos(kPi * (f - fade) / (top - fade));
      sum += gain * std::sin(2 * kPi * f * n / fast);
    }
    const double x = kPi * n / (reach + 1), window = 0.42 + 0.5 * std::cos(x) + 0.08 * std::cos(2 * x);
    const double tap = 2 / fast * sum * top / points * window * scale;
    // `taps` runs from the oldest sample to the newest.
    filter[static_cast<std::size_t>(reach + n)] = static_cast<float>(tap);
    filter[static_cast<std::size_t>(reach - n)] = static_cast<float>(-tap);
  }
}

const Radiation& Radiation::at(double outputRate) {
  struct Kept {
    Radiation radiation;
    Kept* next;
  };
  // A list that only grows. A lock would do, but the browser build has none.
  struct List {
    std::atomic<Kept*> first{nullptr};
    ~List() {
      for (Kept* k = first; k;) { Kept* next = k->next; delete k; k = next; }
    }
  };
  static List list;
  for (const Kept* k = list.first; k; k = k->next)
    if (k->radiation.rate == outputRate) return k->radiation;
  auto* kept = new Kept{Radiation(outputRate), list.first};
  while (!list.first.compare_exchange_weak(kept->next, kept)) {}
  return kept->radiation;
}

double Flute::HighPass::process(double x) {
  const double y = b0 * x + s1;
  s1 = b1 * x - a1 * y + s2;
  s2 = b2 * x - a2 * y;
  return y;
}

void Flute::prepare(const Radiation& r) {
  radiation = &r;
  const double fast = r.outputRate() * r.factor();
  jet.setRate(fast);
  note.setRate(fast / jet.stepSize());
  const double w = std::tan(kPi * kRumbleHz / r.outputRate()), n = 1 / (1 + std::sqrt(2.0) * w + w * w);
  for (auto& sound : rumble)
    for (auto& h : sound) h = {n, -2 * n, n, 2 * (w * w - 1) * n, (1 - std::sqrt(2.0) * w + w * w) * n, 0, 0};
  alive = false;
}

void Flute::start(int midi, double loudness, double r, const Style& style, std::uint32_t seed) {
  if (midi < kLowestNote || midi > kHighestNote) return;
  const AirColumn& column = kAirColumns[midi - kLowestNote];
  ratio = ratioGoal = r;
  ratioSteps = 0;
  waiting = 0;
  overblow = style.overblow;
  behind = near = overblow;
  cameFrom = startsOn(overblow);
  jumped = 0;
  note.start(column, loudness, r, style, seed);
  jet.start(column, note.next(), r, seed ^ 0x5bd1e995u);
  jet.setNoise(style.noise);
  fingered = midi;
  jet.setNudge(nominalHz(midi) * r * startsOn(overblow));
  for (auto& p : past) p.fill(0);
  at = used = made = 0;
  for (auto& sound : rumble)
    for (auto& h : sound) h.s1 = h.s2 = 0;
  alive = true;
}

void Flute::slurTo(int midi, double loudness, double r) {
  if (!alive || midi < kLowestNote || midi > kHighestNote) return;
  if (jet.changing()) {
    waiting = midi;
    waitingLoudness = loudness;
    waitingRatio = r;
    return;
  }
  const AirColumn& column = kAirColumns[midi - kLowestNote];
  waiting = 0;
  ratio = ratioGoal = r;
  ratioSteps = 0;
  note.slurTo(column, loudness, r);
  fingered = midi;
  jet.setNudge(nominalHz(midi) * r * startsOn(overblow));
  jet.change(column, r, kFingers);
}

void Flute::setOverblow(double v, double seconds) {
  const double before = overblow;
  overblow = v;
  note.setOverblow(v);
  if (!alive) return;
  if (startsOn(v) != startsOn(before)) jet.setNudge(nominalHz(fingered) * ratio * startsOn(v));
  // Low notes can hang on to the octave when the jet has turned back.
  if (v < kBack && before >= kBack) note.steer();
  // A jump: it has got well ahead of where it was a moment ago. Once it has arrived, the note is aimed.
  behind += (v - behind) * (1 - std::exp(-seconds / 0.06));
  near += (v - near) * (1 - std::exp(-seconds / 0.008));
  jumped = std::max(jumped, std::abs(v - behind));
  if (std::abs(v - near) > 0.02) return;
  // The bigger the jump, the more firmly.
  const double firmly = std::clamp((jumped - kJump) / kJump, 0.0, 1.0);
  if (firmly > 0 && startsOn(v) != cameFrom) note.steer(kFirmly * firmly);
  jumped = 0;
  cameFrom = startsOn(v);
}

void Flute::moveTo(double loudness, double r, double seconds) {
  if (!alive) return;
  if (waiting) {
    waitingLoudness = loudness;
    waitingRatio = r;
    return;
  }
  note.moveTo(loudness, r, seconds);
  ratioGoal = r;
  ratioSteps = std::max(static_cast<int>(std::lround(seconds * jet.sampleRate() / jet.stepSize())), 1);
}

void Flute::render(float* whole, float* lips, float* open, int frames) {
  const auto& taps = radiation->taps();
  const int n = static_cast<int>(taps.size()), times = radiation->factor();
  float* const outs[kSounds] = {whole, lips, open};
  const std::size_t sounds = lips && open ? kSounds : 1;
  for (int i = 0; i < frames; ++i) {
    if (!alive) {
      for (std::size_t s = 0; s < sounds; ++s) outs[s][i] = 0;
      continue;
    }
    for (int k = 0; k < times; ++k) {
      if (used == made) {
        if (waiting && !jet.changing()) slurTo(waiting, waitingLoudness, waitingRatio);
        if (ratioSteps > 0) {
          ratio += (ratioGoal - ratio) / ratioSteps--;
          jet.setRatio(ratio);
        }
        jet.run(note.next(), source[0].data(), source[1].data(), source[2].data());
        used = 0;
        made = jet.stepSize();
        // Rung out: far below hearing. Ending here also keeps the
        // numbers from getting so small that they slow the processor down.
        if (!note.blowing() && jet.energy() < 1e-7) alive = false;
      }
      for (std::size_t s = 0; s < sounds; ++s)
        past[s][static_cast<std::size_t>(at)] = past[s][static_cast<std::size_t>(at + kHistory)] = static_cast<float>(source[s][static_cast<std::size_t>(used)]);
      ++used;
      at = at + 1 == kHistory ? 0 : at + 1;
    }
    for (std::size_t s = 0; s < sounds; ++s) {
      const float* x = past[s].data() + at + kHistory - n;
      float a = 0, b = 0, c = 0, d = 0;
      int j = 0;
      for (; j + 4 <= n; j += 4) {
        a += taps[static_cast<std::size_t>(j)] * x[j];
        b += taps[static_cast<std::size_t>(j + 1)] * x[j + 1];
        c += taps[static_cast<std::size_t>(j + 2)] * x[j + 2];
        d += taps[static_cast<std::size_t>(j + 3)] * x[j + 3];
      }
      for (; j < n; ++j) a += taps[static_cast<std::size_t>(j)] * x[j];
      outs[s][i] = static_cast<float>(rumble[s][1].process(rumble[s][0].process((a + b) + (c + d))));
    }
  }
}

}  // namespace flute
