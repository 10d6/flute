// Holds the C++ flute to the research model (tests/reference/), and checks that
// notes speak, end and stay finite. Where a later PR improves on the research,
// change the limit or the reference on purpose and say so.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "../src/model/Flute.h"
#include "../src/model/Mics.h"

using namespace flute;

static int failures = 0;
static void check(bool ok, const std::string& what) {
  if (!ok) { std::printf("FAIL  %s\n", what.c_str()); ++failures; }
}

static std::vector<std::vector<std::string>> table(const std::string& path) {
  std::ifstream in(path);
  std::vector<std::vector<std::string>> rows;
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty() || line[0] == '#') continue;
    std::stringstream s(line);
    std::vector<std::string> row;
    for (std::string cell; std::getline(s, cell, ',');) row.push_back(cell);
    rows.push_back(row);
  }
  return rows;
}

static double loudnessOf(const std::string& s) { return s == "pp" ? 0 : s == "mf" ? 0.5 : 1; }
static double median(std::vector<double> v) { std::sort(v.begin(), v.end()); return v.empty() ? 0 : v[v.size() / 2]; }

// One frequency in a stretch of sound, through a Hann window.
static std::complex<double> tone(const float* x, int n, double hz, double rate) {
  std::complex<double> sum = 0, turn = 1;
  const auto step = std::polar(1.0, -2 * kPi * hz / rate);
  for (int i = 0; i < n; ++i, turn *= step) sum += static_cast<double>(x[i]) * (0.5 - 0.5 * std::cos(2 * kPi * i / n)) * turn;
  return sum * 4.0 / static_cast<double>(n);
}

struct Heard { double hz = 0, level = 0; std::vector<double> h; bool right = false; };

// Strengths of n / 2 evenly spaced frequencies; n is a power of two.
static std::vector<double> spectrum(const float* x, int length, std::size_t n) {
  std::vector<std::complex<double>> a(n);
  for (std::size_t i = 0, j = 0; i < n; ++i) {
    a[j] = i < static_cast<std::size_t>(length) ? x[i] * (0.5 - 0.5 * std::cos(2 * kPi * static_cast<double>(i) / length)) : 0;
    std::size_t bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
  }
  for (std::size_t len = 2; len <= n; len *= 2) {
    const auto turn = std::polar(1.0, -2 * kPi / static_cast<double>(len));
    for (std::size_t i = 0; i < n; i += len) {
      std::complex<double> w = 1;
      for (std::size_t k = i; k < i + len / 2; ++k, w *= turn) {
        const auto u = a[k], v = a[k + len / 2] * w;
        a[k] = u + v;
        a[k + len / 2] = u - v;
      }
    }
  }
  std::vector<double> out(n / 2);
  for (std::size_t i = 0; i < n / 2; ++i) out[i] = std::abs(a[i]) * 4 / length;
  return out;
}

// Pitch near `expected`, level and harmonics of a held sound. The right note, as in
// the research: the strongest frequency is one of its harmonics, and the note itself is there.
static Heard hear(const float* x, int n, double expected, double rate) {
  Heard out;
  const std::size_t size = 1u << 17;
  const auto s = spectrum(x, n, size);
  const double df = rate / static_cast<double>(size);
  const auto strongest = [&](double lo, double hi) {
    return static_cast<std::size_t>(std::max_element(s.begin() + static_cast<long>(lo / df), s.begin() + static_cast<long>(hi / df)) - s.begin());
  };
  const std::size_t top = strongest(100, 6000), own = strongest(expected * 0.94, expected * 1.06);
  out.hz = static_cast<double>(own) * df;
  const double times = static_cast<double>(top) * df / expected;
  out.right = std::abs(times - std::round(times)) < 0.06 && times > 0.9 && s[own] > 0.02 * s[top] && s[top] > 1e-3;
  for (int k = 0; k < 6; ++k) {   // sharpen: how far the phase turns between two halves
    const int half = n / 2;
    const double turn = std::arg(tone(x + half, half, out.hz, rate) / tone(x, half, out.hz, rate) * std::polar(1.0, -2 * kPi * out.hz * half / rate));
    out.hz += turn / (2 * kPi) * rate / half;
  }
  double sum = 0, most = 0;
  for (int k = 1; k <= 12; ++k) {
    const double a = k * out.hz < 0.45 * rate ? std::abs(tone(x, n, k * out.hz, rate)) : 0;
    out.h.push_back(a);
    sum += a * a / 2;
    most = std::max(most, a);
  }
  out.level = 20 * std::log10(std::sqrt(sum) / 20e-6 + 1e-9);
  for (auto& a : out.h) a = 20 * std::log10(a / most + 1e-9);
  return out;
}

static std::vector<float> play(Flute& f, double rate, double seconds, int midi, double loudness, const Style& style, std::uint32_t seed = 1) {
  std::vector<float> out(static_cast<std::size_t>(seconds * rate));
  f.start(midi, loudness, 1, style, seed);
  f.render(out.data(), static_cast<int>(out.size()));
  return out;
}
static Heard steady(const std::vector<float>& x, double from, double rate, int midi) {
  const int a = static_cast<int>(from * rate);
  return hear(x.data() + a, static_cast<int>(0.48 * rate), nominalHz(midi), rate);
}

// The jet and the air column alone, sample for sample, at the research's rate.
static void traces(const std::string& root) {
  const auto rows = table(root + "/tests/reference/traces.csv");
  for (std::size_t c = 1; c < rows[0].size(); ++c) {
    int midi = 0;
    char loud[4] = "";
    std::sscanf(rows[0][c].c_str(), "v_%d_%3s", &midi, loud);
    const AirColumn& column = kAirColumns[midi - kLowestNote];
    const Hold hold = holdFor(column, loudnessOf(loud));
    Jet jet;
    jet.setRate(176400);
    jet.start(column, hold, 1, 1);
    jet.kick(0.1);
    std::vector<double> v{0};
    const std::size_t length = std::stoul(rows.back()[0]) + 1;
    while (v.size() < length) {
      double radiated[Jet::kStep], hole[Jet::kStep];
      jet.run(hold, radiated, hole);
      v.insert(v.end(), hole, hole + jet.stepSize());
    }
    double off = 0, all = 0;
    for (std::size_t r = 1; r < rows.size(); ++r) {
      const double want = std::stod(rows[r][c]), got = v[std::stoul(rows[r][0])];
      off += (want - got) * (want - got);
      all += want * want;
    }
    const double apart = std::sqrt(off / all);
    std::printf("trace %d %s: %.4f %% apart\n", midi, loud, 100 * apart);
    check(apart < 0.05, "the jet of note " + std::to_string(midi) + " follows the research");
  }
}

// How a note begins or a slur lands: when its level and its fundamental have
// both arrived for good, and how far the start is louder than the note.
struct Arrival { double settled = 0, over = -99; };   // ms, dB
static Arrival arrival(const float* x, int length, double hz, double rate) {
  const int hop = static_cast<int>(0.005 * rate), w = static_cast<int>(0.02 * rate), wide = std::max(w, static_cast<int>(4 * rate / hz)), n = (length - wide) / hop;
  std::vector<double> level, own;
  for (int i = 0; i < n; ++i) {
    double sum = 0;
    for (int k = 0; k < w; ++k) sum += static_cast<double>(x[i * hop + k]) * x[i * hop + k];
    level.push_back(std::sqrt(sum / w));
    own.push_back(std::abs(tone(x + i * hop, wide, hz, rate)));
  }
  const auto from = static_cast<std::ptrdiff_t>(0.72 * n);
  const double held = median({level.begin() + from, level.end()}), heldOwn = median({own.begin() + from, own.end()});
  Arrival a;
  for (std::size_t i = 0; i < static_cast<std::size_t>(from); ++i) {
    const double l = 20 * std::log10(level[i] / held + 1e-9), o = 20 * std::log10(own[i] / heldOwn + 1e-9);
    a.over = std::max(a.over, l);
    if (l < -6 || l > 4 || o < -7) a.settled = static_cast<double>(i + 1) * 5;
  }
  return a;
}

// Starts don't squeak, and come quickly, from soft to hard tonguing.
static void starts(double rate) {
  const Radiation radiation(rate);
  Flute f;
  f.prepare(radiation);
  int squeaks = 0, late = 0, all = 0;
  std::vector<double> settled;
  std::string worst;
  for (int midi = kLowestNote; midi <= kHighestNote; ++midi)
    for (double loudness : {0.1, 0.5, 1.0})
      for (double tongue : {0.5, 1.0, 1.6})
        for (std::uint32_t seed = 0; seed < 3; ++seed) {
          const auto x = play(f, rate, 0.7, midi, loudness, {tongue, 1, 1}, seed * 71 + static_cast<std::uint32_t>(midi));
          const Arrival a = arrival(x.data(), static_cast<int>(x.size()), nominalHz(midi), rate);
          ++all;
          settled.push_back(a.settled);
          if (a.over > 5) ++squeaks;
          if (a.settled > 200) ++late;
          if (a.over > 5 || a.settled > 200) worst += " " + std::to_string(midi);
        }
  std::printf("starts: %d squeak and %d of %d are late; there after %.0f ms (median):%s\n", squeaks, late, all, median(settled), worst.c_str());
  check(squeaks <= 10 && late <= 20, "starts don't squeak or come late");
}

// In a soft note the air comes first, as it does on the real flute, and then the note as surely as without it.
static void leads(double rate) {
  const Radiation radiation(rate);
  Flute f;
  f.prepare(radiation);
  int bad = 0, all = 0;
  std::vector<double> air, own, there;
  std::string worst;
  for (int midi = kLowestNote; midi <= kHighestNote; ++midi)
    for (double loudness : {0.0, 0.25, 0.5, 1.0})
      for (double tongue : {0.0, 0.5, 1.0, 1.6})
        for (std::uint32_t seed = 0; seed < 3; ++seed) {
          Style s{tongue, 1, 1};
          s.lead = 1;
          const auto x = play(f, rate, 0.9, midi, loudness, s, seed * 71 + static_cast<std::uint32_t>(midi));
          const double hz = nominalHz(midi);
          const Arrival a = arrival(x.data(), static_cast<int>(x.size()), hz, rate);
          ++all;
          if (a.over > 5 || a.settled > (tongue > 0 ? 250 : 400) || !steady(x, 0.4, rate, midi).right) ++bad, worst += " " + std::to_string(midi);
          if (loudness > 0 || tongue != 1) continue;
          there.push_back(a.settled);
          const auto part = [&](double from, double lo, double hi) {
            const auto sp = spectrum(x.data() + static_cast<std::size_t>(from * rate), static_cast<int>(0.022 * rate), 1 << 14);
            double sum = 0;
            for (auto i = static_cast<std::size_t>(lo / rate * (1 << 14)); i < static_cast<std::size_t>(hi / rate * (1 << 14)); ++i) sum += sp[i] * sp[i];
            return 10 * std::log10(sum + 1e-20);
          };
          const double up = std::max(3.5 * hz, 1500.0);
          air.push_back(part(0.01, up, 9000) - part(0.5, up, 9000));
          own.push_back(part(0.01, 0.7 * hz, 2.5 * hz) - part(0.5, 0.7 * hz, 2.5 * hz));
        }
  std::printf("air first: %d of %d start well; at pp the air is at %.0f dB and the note at %.0f, 10 to 32 ms in; there after %.0f ms;%s\n", all - bad, all, median(air), median(own),
              median(there), worst.c_str());
  check(bad <= all / 50 && median(own) < -25 && median(air) > -16, "air comes first in soft notes");
}

// Every slur up to an octave lands within 150 ms.
static void slurs(double rate) {
  const Radiation radiation(rate);
  Flute f;
  f.prepare(radiation);
  int landed = 0, all = 0;
  std::string missed;
  std::vector<double> settled;
  std::vector<float> x(static_cast<std::size_t>(0.6 * rate));
  for (int from = kLowestNote; from <= kHighestNote; ++from)
    for (int to = std::max(from - 12, kLowestNote); to <= std::min(from + 12, kHighestNote); ++to)
      for (double loudness : {0.0, 0.5, 1.0}) {
        if (to == from) continue;
        play(f, rate, 0.3, from, loudness, {1, 1, 1}, static_cast<std::uint32_t>(from * 7 + to));
        f.slurTo(to, loudness);
        f.render(x.data(), static_cast<int>(x.size()));
        const Arrival a = arrival(x.data(), static_cast<int>(x.size()), nominalHz(to), rate);
        ++all;
        settled.push_back(a.settled);
        if (steady(x, 0.11, rate, to).right && a.settled <= 150) ++landed;
        else missed += " " + std::to_string(from) + ">" + std::to_string(to);
      }
  std::printf("slurs: %d of %d land, after %.0f ms (median); missed:%s\n", landed, all, median(settled), missed.c_str());
  check(landed >= all * 0.98, "slurs land");
}

static void notes(const std::string& root, double rate, double leastRate = Radiation::kLeastRate) {
  const auto rows = table(root + "/tests/reference/notes.csv");
  const Radiation radiation(rate, leastRate);
  Flute f;
  f.prepare(radiation);
  std::vector<double> cents, level, tones;
  std::string worst[3];
  double most[3] = {};
  int unlike = 0;
  std::size_t own = 0;
  for (std::size_t r = 1; r < rows.size(); ++r) {
    const int midi = std::stoi(rows[r][0]);
    const std::string name = rows[r][0] + " " + rows[r][1];
    Style style;
    style.noise = 1;     // some high notes need it to begin, as they do in the research
    Heard h;      // a start that misses may be tried again: `speaks` is what counts those
    for (std::uint32_t seed = 1; seed <= 3 && !h.right; ++seed) h = steady(play(f, rate, 1.5, midi, loudnessOf(rows[r][1]), style, seed), 0.9, rate, midi);
    check(h.right, "note " + name + " speaks");
    if (!h.right) continue;
    double sum = 0;
    int n = 0;
    for (int k = 0; k < 8; ++k) {
      const double want = std::stod(rows[r][static_cast<std::size_t>(4 + k)]);
      if ((k + 1) * h.hz > 5000 || want < -40) continue;
      sum += std::pow(h.h[static_cast<std::size_t>(k)] - want, 2);
      ++n;
    }
    const double d[3] = {std::abs(1200 * std::log2(h.hz / std::stod(rows[r][2]))), std::abs(h.level - std::stod(rows[r][3])), std::sqrt(sum / n)};
    // The research's loud E5 and F5 have a second note in them, so these two are blown
    // otherwise here (kOwnLips); `alone` looks after them.
    if ((midi == 76 || midi == 77) && rows[r][1] != "pp") {
      ++own;
      check(d[0] < 6, "note " + name + " is in tune");
      continue;
    }
    cents.push_back(d[0]);
    level.push_back(d[1]);
    tones.push_back(d[2]);
    if (d[2] > 3) ++unlike;
    for (int k = 0; k < 3; ++k) if (d[k] > most[k]) { most[k] = d[k]; worst[k] = name; }
  }
  std::printf("%.0f Hz (jet at %.0f): %zu of %zu speak; pitch %.2f cents (worst %.2f, %s), level %.2f dB (%.2f, %s), harmonics %.2f dB rms (%.2f, %s)\n", rate,
              rate * radiation.factor(), cents.size() + own, rows.size() - 1, median(cents), most[0], worst[0].c_str(), median(level), most[1], worst[1].c_str(), median(tones), most[2], worst[2].c_str());
  check(most[0] < 3 && most[1] < 2.5 && median(tones) < 1 && unlike <= 3, "every note is close to the research");
}

// With everything random switched on, on several seeds: does the right note speak?
static void speaks(double rate, double leastRate = Radiation::kLeastRate) {
  const Radiation radiation(rate, leastRate);
  Flute f;
  f.prepare(radiation);
  int right = 0, all = 0;
  std::string wrong;
  for (int midi = kLowestNote; midi <= kHighestNote; ++midi)
    for (double loudness : {0.0, 0.25, 0.5, 0.75, 1.0})
      for (double tongue : {0.5, 1.0, 1.5}) {
        const auto x = play(f, rate, 1.1, midi, loudness, {tongue, 1, 1}, static_cast<std::uint32_t>(++all));
        if (steady(x, 0.6, rate, midi).right) ++right;
        else wrong += " " + std::to_string(midi) + "@" + std::to_string(loudness).substr(0, 4);
      }
  std::printf("jet at %.0f: %d of %d right with wander and noise; wrong:%s\n", rate * radiation.factor(), right, all, wrong.c_str());
  check(right >= 550, "nearly every note speaks (the research: 549 of 555)");
}

// The player's tuning at loudnesses between the table's, and notes that swell and
// bend while they sound.
static void tuning(double rate) {
  const Radiation radiation(rate);
  Flute f;
  f.prepare(radiation);
  std::vector<double> off;
  int held = 0, moves = 0;
  std::string lost;
  std::vector<float> x(static_cast<std::size_t>(rate));
  for (int midi = kLowestNote; midi <= kHighestNote; ++midi) {
    for (double loudness : {0.0, 0.25, 0.5, 0.75, 1.0})
      for (std::uint32_t seed = 1; seed <= 3; ++seed) {
        f.start(midi, loudness, inTune(midi, loudness, 1), {1, 0, 1}, seed);
        f.render(x.data(), static_cast<int>(rate));
        const Heard h = steady(x, 0.5, rate, midi);
        if (!h.right) continue;
        off.push_back(std::abs(1200 * std::log2(h.hz / nominalHz(midi))));
        break;
      }
    // pp to ff, ff to pp, and up and down two semitones, over half a second.
    const double moved[4][3] = {{0, 1, 0}, {1, 0, 0}, {0.5, 0.5, 2}, {0.5, 0.5, -2}};
    for (const auto& m : moved) {
      f.start(midi, m[0], inTune(midi, m[0], 1), {1, 1, 1}, 5);
      f.render(x.data(), static_cast<int>(0.6 * rate));
      if (!steady(x, 0.1, rate, midi).right) continue;   // it missed at the start: `speaks` counts those
      const int blocks = 200, frames = static_cast<int>(0.5 * rate / blocks);
      for (int b = 1; b <= blocks; ++b) {
        const double t = static_cast<double>(b) / blocks, loudness = m[0] + (m[1] - m[0]) * t;
        f.moveTo(loudness, inTune(midi, loudness, 1) * std::exp2(m[2] * t / 12), frames / rate);
        f.render(x.data(), frames);
      }
      f.render(x.data(), static_cast<int>(0.8 * rate));
      const Heard h = hear(x.data() + static_cast<int>(0.2 * rate), static_cast<int>(0.48 * rate), nominalHz(midi) * std::exp2(m[2] / 12), rate);
      ++moves;
      if (h.right && std::abs(1200 * std::log2(h.hz / nominalHz(midi)) - 100 * m[2]) < 30) ++held;
      else lost += " " + std::to_string(midi) + (m[2] > 0 ? "up" : m[2] < 0 ? "down" : m[1] > 0 ? "swell" : "fade");
    }
  }
  std::printf("tuning: %.1f cents off (median), %.1f at most; %d of %d held through swells and bends; lost:%s\n", median(off), *std::max_element(off.begin(), off.end()), held, moves, lost.c_str());
  check(*std::max_element(off.begin(), off.end()) < 8, "notes are in tune at every loudness");
  check(held >= moves - 5, "notes hold through swells and bends");
}

// Vibrato: how far the pitch swings at pp, mf and ff in the middle octave,
// against the Iowa player's 7, 15 and 21 cents (medians). And even at its
// deepest, soon after the tongue, no note is lost.
static void vibrato(double rate) {
  const Radiation radiation(rate);
  Flute f;
  f.prepare(radiation);
  std::vector<float> x(static_cast<std::size_t>(2.4 * rate));
  const double iowa[3] = {7.2, 15.4, 21.1};
  for (int d = 0; d < 3; ++d) {
    std::vector<double> swings;
    for (int midi = 72; midi <= 83; ++midi) {
      Style style{1, 1, 1};
      style.vibrato = {1, 4.8, 0.1};
      f.start(midi, d / 2.0, inTune(midi, d / 2.0, 1), style, static_cast<std::uint32_t>(midi));
      f.render(x.data(), static_cast<int>(x.size()));
      std::vector<double> hz;   // the phase of the fundamental, every 5 ms
      const int hop = static_cast<int>(0.005 * rate), wide = static_cast<int>(0.03 * rate);
      double last = 0;
      for (int at = static_cast<int>(0.8 * rate); at + wide < static_cast<int>(x.size()); at += hop) {
        const double phase = std::arg(tone(x.data() + at, wide, nominalHz(midi), rate));
        if (!hz.empty() || last != 0) hz.push_back(std::remainder(phase + 2 * kPi * nominalHz(midi) * hop / rate - last, 2 * kPi));
        last = phase;
      }
      // Turned this way, a note in tune advances by the same angle each hop.
      const double usual = median(hz);
      double sum = 0;
      for (double a : hz) sum += std::pow(1200 * std::log2(1 + (a - usual) / (2 * kPi) * rate / hop / nominalHz(midi)), 2);
      swings.push_back(std::sqrt(2 * sum / static_cast<double>(hz.size())));
    }
    std::printf("vibrato %s: +-%.1f cents (Iowa %.1f)\n", d == 0 ? "pp" : d == 1 ? "mf" : "ff", median(swings), iowa[d]);
    check(median(swings) > 0.7 * iowa[d] && median(swings) < 1.35 * iowa[d], "vibrato is as deep as the player's");
  }
  int kept = 0, all = 0;
  std::string lost;
  for (int midi = kLowestNote; midi <= kHighestNote; ++midi)
    for (double loudness : {0.0, 0.5, 1.0})
      for (double hz : {3.0, 8.0}) {
        Style style{1, 1, 1};
        style.vibrato = {1.5, hz, 0};
        f.start(midi, loudness, 1, style, static_cast<std::uint32_t>(midi + 7 * hz));
        f.render(x.data(), static_cast<int>(x.size()));
        ++all;
        if (steady(x, 0.8, rate, midi).right && steady(x, 1.8, rate, midi).right) ++kept;
        else lost += " " + std::to_string(midi) + "@" + std::to_string(loudness).substr(0, 3);
      }
  std::printf("deepest vibrato: %d of %d kept their note; lost:%s\n", kept, all, lost.c_str());
  check(kept >= all - 4, "deep vibrato keeps the note");
}

// Breathed starts, any amount of air and flutter-tongue
// all still play the right note.
static void techniques(double rate) {
  const Radiation radiation(rate);
  Flute f;
  f.prepare(radiation);
  const auto count = [&](const char* name, double least, auto&& styleFor) {
    int right = 0, all = 0;
    std::string wrong;
    for (int midi = kLowestNote; midi <= kHighestNote; ++midi)
      for (double loudness : {0.0, 0.5, 1.0}) {
        const Style style = styleFor(midi);
        const auto x = play(f, rate, 1.1, midi, loudness, style, static_cast<std::uint32_t>(midi * 13 + 100 * loudness));
        ++all;
        if (steady(x, 0.6, rate, midi).right) ++right;
        else wrong += " " + std::to_string(midi) + "@" + std::to_string(loudness).substr(0, 3);
      }
    std::printf("%s: %d of %d right; wrong:%s\n", name, right, all, wrong.c_str());
    check(right >= least * all, std::string(name) + " plays the right notes");
  };
  count("breathed starts", 0.97, [](int) { return Style{0.02, 1, 1}; });
  count("no air", 0.99, [](int) { return Style{1, 1, 0}; });
  count("four times the air", 0.94, [](int) { return Style{1, 1, 4}; });
  count("puffs", 0.96, [](int) { Style s{1, 1, 1}; s.puff = 1; return s; });
  count("flutter", 0.96, [](int) { Style s{1, 1, 1}; s.flutter = {1, 25, kFlutterOn}; return s; });
}

// The strongest harmonic of a low note, from its spectrum.
static double strongest(const std::vector<float>& x, double from, double rate, int midi) {
  const auto s = spectrum(x.data() + static_cast<std::size_t>(from * rate), static_cast<int>(0.25 * rate), 1 << 17);
  const double df = rate / (1 << 17);
  const auto at = [&](double hz) { return s.begin() + static_cast<std::ptrdiff_t>(hz / df); };
  return static_cast<double>(std::max_element(at(150), at(5500)) - s.begin()) * df / nominalHz(midi);
}

// Turning the jet runs low notes up through their harmonics and back, whether
// they are held or started there.
static void overblowing(double rate) {
  const Radiation radiation(rate);
  Flute f;
  f.prepare(radiation);
  std::vector<float> x(static_cast<std::size_t>(0.6 * rate)), block(64);
  int back = 0, notes = 0, fewest = 99, clean = 0, asked = 0;
  for (int midi = kLowestNote; midi <= 72; ++midi)
    for (double loudness : {0.2, 0.5, 0.8}) {
      std::vector<int> heard;
      const auto listen = [&](const std::vector<float>& y, double from) {
        const double h = strongest(y, from, rate, midi);
        ++asked;
        if (std::abs(h - std::round(h)) < 0.05 * h) ++clean;
        heard.push_back(static_cast<int>(std::round(h)));
      };
      for (int k = 0; k <= 10; ++k) {
        Style s{1, 1, 1};
        s.overblow = k / 10.0;
        listen(play(f, rate, 0.7, midi, loudness, s, static_cast<std::uint32_t>(midi * 13 + k)), 0.4);
      }
      std::sort(heard.begin(), heard.end());
      fewest = std::min(fewest, static_cast<int>(std::unique(heard.begin(), heard.end()) - heard.begin()));
      // Held: up over a second, back over a second, and settled.
      f.start(midi, loudness, 1, Style{1, 1, 1}, static_cast<std::uint32_t>(midi));
      f.render(x.data(), static_cast<int>(x.size()));
      const int blocks = static_cast<int>(2 * rate / 64);
      for (int i = 0; i <= blocks; ++i) {
        const double t = 2.0 * i / blocks;
        f.setOverblow(t < 1 ? t : 2 - t, 64 / rate);
        f.moveTo(loudness, 1, 64 / rate);
        f.render(block.data(), 64);
      }
      f.render(x.data(), static_cast<int>(x.size()));
      f.render(x.data(), static_cast<int>(x.size()));
      ++notes;
      if (steady(x, 0.0, rate, midi).right) ++back;
      else std::printf("  %d at %.1f stays at %.2f\n", midi, loudness, strongest(x, 0.2, rate, midi));
    }
  // A quick jump to another harmonic lands there or near it, and back on the note.
  int jumps = 0, moved = 0, home = 0;
  for (int midi = kLowestNote; midi <= 69; ++midi) {
    f.start(midi, 0.55, 1, Style{1, 1, 1}, static_cast<std::uint32_t>(midi * 3));
    f.render(x.data(), static_cast<int>(x.size()));
    double v = 0;
    for (double to : {0.34, 0.53, 0.0, 0.53, 0.34, 0.0}) {
      for (int i = 0; i < static_cast<int>(0.3 * rate / 64); ++i) {
        v += (to - v) * (1 - std::exp(-64 / (0.02 * rate)));
        f.setOverblow(v, 64 / rate);
        f.moveTo(0.55, 1, 64 / rate);
        f.render(block.data(), 64);
      }
      f.render(x.data(), static_cast<int>(x.size()));
      ++jumps;
      const auto sp = spectrum(x.data(), static_cast<int>(0.25 * rate), 1 << 16);
      const double df = rate / (1 << 16);
      std::vector<double> h;
      for (int k = 1; k <= 8; ++k) {
        const double at = k * nominalHz(midi) / df;
        h.push_back(*std::max_element(sp.begin() + static_cast<std::ptrdiff_t>(at * 0.97), sp.begin() + static_cast<std::ptrdiff_t>(at * 1.04)));
      }
      const double top = *std::max_element(h.begin(), h.end());
      int lowest = 1;
      while (h[static_cast<std::size_t>(lowest - 1)] < 0.2 * top) ++lowest;
      if (to == 0 ? lowest == 1 : std::abs(lowest - startsOn(to)) <= 1 && lowest > 1) ++moved;
      if (to == 0 && lowest == 1) ++home;
    }
  }
  std::printf("jumps: %d of %d land on the harmonic asked for or the next; %d of 22 come home\n", moved, jumps, home);
  check(moved >= 0.9 * jumps && home >= 20, "quick jumps land");
  std::printf("overblown: at least %d harmonics on each note to C5; %d of %d are near a harmonic; %d of %d come back\n", fewest, clean, asked, back, notes);
  check(fewest >= 3 && clean >= 0.97 * asked && back >= 0.95 * notes, "low notes overblow and come back");
}

// No second note along with the one played: nothing strong halfway between its harmonics.
static void alone(double rate) {
  const Radiation radiation(rate);
  Flute f;
  f.prepare(radiation);
  int all = 0, split = 0;
  double worst = -99;
  for (int midi = kLowestNote; midi <= kHighestNote; ++midi)
    for (double loudness : {0.0, 0.25, 0.5, 0.75, 1.0})
      for (std::uint32_t seed = 0; seed < 4; ++seed) {
        Style s{seed == 3 ? 0.4 : 1.0, 1, 1};
        s.vibrato.depth = seed % 2 ? 0.7 : 0;
        const auto x = play(f, rate, 1.2, midi, loudness, s, seed * 57 + static_cast<std::uint32_t>(midi));
        const double hz = nominalHz(midi), df = rate / (1 << 16);
        double most = -99;
        for (double from : {0.3, 0.6, 0.9}) {
          const auto sp = spectrum(x.data() + static_cast<std::size_t>(from * rate), static_cast<int>(0.28 * rate), 1 << 16);
          const auto top = [&](double at) {
            return *std::max_element(sp.begin() + static_cast<std::ptrdiff_t>(at * 0.97 / df), sp.begin() + static_cast<std::ptrdiff_t>(at * 1.03 / df));
          };
          most = std::max(most, 20 * std::log10(std::max({top(0.5 * hz), top(1.5 * hz), top(2.5 * hz)}) / std::max({top(hz), top(2 * hz), top(3 * hz)})));
        }
        ++all;
        worst = std::max(worst, most);
        if (most > -15) {
          ++split;
          std::printf("  %d at %.2f: another note at %.0f dB\n", midi, loudness, most);
        }
      }
  std::printf("alone: %d of %d with a second note, the strongest %.0f dB\n", split, all, worst);
  check(split == 0, "one note at a time");
}

// A held note wanders in its overtones but never sinks: the lips keep clear of where a loud note collapses.
// The jet's own sound at the edge adds to the high harmonics and leaves the note's pitch and strength alone.
static void held(double rate) {
  const Radiation radiation(rate);
  Flute f;
  f.prepare(radiation);
  double deepest = 0, least = 99, most = 0;
  int sunk = 0, all = 0;
  for (int midi = kLowestNote; midi <= kHighestNote; ++midi)
    for (double loudness : {0.0, 0.5, 1.0}) {
      Style s{1, 1, 1};
      s.vibrato.depth = 0.7;
      const auto x = play(f, rate, 8, midi, loudness, s, static_cast<std::uint32_t>(midi));
      std::vector<double> level;
      const int w = static_cast<int>(0.1 * rate);
      for (int i = static_cast<int>(0.4 * rate); i + w <= static_cast<int>(x.size()); i += w) {
        double sum = 0;
        for (int k = 0; k < w; ++k) sum += static_cast<double>(x[static_cast<std::size_t>(i + k)]) * x[static_cast<std::size_t>(i + k)];
        level.push_back(10 * std::log10(sum / w + 1e-20));
      }
      const double middle = median(level), dip = middle - *std::min_element(level.begin(), level.end());
      deepest = std::max(deepest, dip);
      ++all;
      if (dip > 8) {
        ++sunk;
        std::printf("  %d at %.1f sinks by %.0f dB\n", midi, loudness, dip);
      }
      if (loudness == 0.5 && midi >= 65) {
        Style plain{1, 0, 0}, edged{1, 0, 0};
        edged.overtones = 1;
        const auto a = play(f, rate, 0.8, midi, loudness, plain, 5), b = play(f, rate, 0.8, midi, loudness, edged, 5);
        const auto part = [&](const std::vector<float>& y, double lo, double hi) {
          const auto sp = spectrum(y.data() + static_cast<std::size_t>(0.4 * rate), static_cast<int>(0.35 * rate), 1 << 16);
          double sum = 0;
          for (auto i = static_cast<std::size_t>(lo / rate * (1 << 16)); i < static_cast<std::size_t>(hi / rate * (1 << 16)); ++i) sum += sp[i] * sp[i];
          return 10 * std::log10(sum);
        };
        least = std::min(least, part(b, 5000, 9000) - part(a, 5000, 9000));
        most = std::max(most, std::abs(part(b, 100, 1.5 * nominalHz(midi)) - part(a, 100, 1.5 * nominalHz(midi))));
      }
    }
  std::printf("held for 8 s with vibrato: %d of %d sink, the deepest dip %.1f dB; the edge's own sound: %+.1f dB or more at 5 to 9 kHz, the note itself within %.2f dB\n", sunk, all, deepest, least, most);
  check(sunk <= 1 && most < 0.5, "held notes don't sink");
}

// The microphones: the octave nearly cancels square to a low note's flute and is back
// near its line; twice as far is half as loud; nothing clicks when they move or the holes change.
static void mics(double rate) {
  const Radiation radiation(rate);
  Flute f;
  f.prepare(radiation);
  const std::size_t n = static_cast<std::size_t>(1.2 * rate);
  std::vector<float> whole(n), lips(n), open(n), left(n), right(n);
  const auto amp = [&](const std::vector<float>& x, double hz) {
    const std::size_t a = static_cast<std::size_t>(0.6 * rate), m = static_cast<std::size_t>(0.5 * rate);
    double c = 0, s = 0;
    for (std::size_t i = 0; i < m; ++i) {
      const double w = 0.5 - 0.5 * std::cos(2 * kPi * static_cast<double>(i) / static_cast<double>(m)), p = 2 * kPi * hz * static_cast<double>(i) / rate;
      c += w * x[a + i] * std::cos(p);
      s += w * x[a + i] * std::sin(p);
    }
    return std::sqrt(c * c + s * s);
  };
  double leastDrop = 99, far = 0;
  for (int midi = kLowestNote; midi < 72; ++midi) {
    Style s{1, 0, 0};
    f.start(midi, 0.5, inTune(midi, 0.5, 1), s, 3);
    f.render(whole.data(), lips.data(), open.data(), static_cast<int>(n));
    const auto heard = [&](double angle, double height, double distance, double h) {
      Mics m;
      m.prepare(rate);
      // Aimed at the middle between the lips and this note's holes: there "square to the flute" is exact.
      m.place(View({angle, height, distance, 0.5 * f.holesAt() / View::kLength, 0}), f.holesAt());
      m.process(lips.data(), open.data(), left.data(), right.data(), static_cast<int>(n));
      return amp(left, h * nominalHz(midi));
    };
    const double square = heard(12, 0, 3, 2) / heard(12, 0, 3, 1), line = heard(-78, -12, 3, 2) / heard(-78, -12, 3, 1);
    leastDrop = std::min(leastDrop, 20 * std::log10(line / square));
    far = std::max(far, std::abs(20 * std::log10(heard(12, 0, 6, 1) / heard(12, 0, 3, 1)) + 6));
  }
  // A smooth sound through moving microphones and changing holes: anything high is a click.
  std::vector<float> tone(n);
  for (std::size_t i = 0; i < n; ++i) tone[i] = static_cast<float>(std::sin(2 * kPi * 440 * static_cast<double>(i) / rate));
  const auto highs = [&](bool moving) {
    Mics m;
    m.prepare(rate);
    for (std::size_t i = 0; i + 32 <= n; i += 32) {
      const double t = static_cast<double>(i) / rate;
      Place p;
      if (moving) p.angle = 60 * std::sin(6 * t), p.distance = 1.5 + std::sin(5 * t), p.aim = 0.5 + 0.5 * std::sin(7 * t);
      m.place(View(p), moving && std::fmod(t, 0.2) > 0.1 ? 0.27 : 0.6);
      m.process(tone.data() + i, tone.data() + i, left.data() + i, right.data() + i, 32);
    }
    const auto s = spectrum(left.data() + static_cast<std::size_t>(0.3 * rate), static_cast<int>(0.8 * rate), 1 << 17);
    double top = 0, all = 0;
    for (std::size_t i = 0; i < s.size(); ++i) (static_cast<double>(i) * rate / (1 << 17) > 3000 ? top : all) += s[i] * s[i];
    return std::sqrt(top / all);
  };
  const double clicks = highs(true);
  std::printf("mics at %.0f Hz: the octave is at least %.0f dB up from square-on to end-on; twice as far within %.1f dB of half as loud; moving, highs at %.0e\n", rate, leastDrop, far, clicks);
  check(leastDrop > 12 && far < 1 && clicks < 2e-3, "the microphones hear lips and holes");
}

static void ends(double rate) {
  const Radiation radiation(rate);
  Flute f;
  f.prepare(radiation);
  std::vector<float> x(static_cast<std::size_t>(rate));
  for (int midi = kLowestNote; midi <= kHighestNote; midi += 3)
    for (double loudness : {0.0, 1.0}) {
      f.start(midi, loudness, 1, {1, 1, 1}, 7);
      f.render(x.data(), static_cast<int>(0.5 * rate));
      f.stop(0.08);
      f.render(x.data(), static_cast<int>(rate));
      check(!f.sounding(), "note " + std::to_string(midi) + " ends within a second");
      bool finite = true;
      for (float v : x) finite = finite && std::isfinite(v);
      check(finite, "note " + std::to_string(midi) + " stays finite");
    }
}

static void speed(double rate) {
  const Radiation radiation(rate);
  Flute f;
  f.prepare(radiation);
  for (int midi : {60, 72, 84, 96}) {
    const auto t = std::chrono::steady_clock::now();
    const auto x = play(f, rate, 5, midi, 0.5, {1, 1, 1});
    std::printf("speed, note %d: %.0f x real time\n", midi, 5 / std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count());
  }
}

int main(int argc, char** argv) {
  const std::string root = argc > 1 ? argv[1] : ".";
  traces(root);
  for (double rate : {44100.0, 48000.0, 96000.0}) notes(root, rate);
  speaks(48000);
  starts(48000);
  leads(48000);
  slurs(48000);
  tuning(48000);
  vibrato(48000);
  techniques(48000);
  overblowing(48000);
  held(48000);
  alone(48000);
  mics(48000);
  mics(96000);
  ends(48000);
  speed(48000);
  if (argc > 2) {   // the choice of rate, by hand
    notes(root, 44100, 176400);
    notes(root, 44100, 44100);
    speaks(44100, 176400);
  }
  if (!failures) std::printf("OK\n");
  return failures != 0;
}
