// Checks src/model/Tables.h without the research repo: that it is complete and
// physically sensible, and that the reference numbers cover the same notes.
#include <cmath>
#include <complex>
#include <cstdio>
#include <fstream>
#include <string>

#include "../src/model/Tables.h"

static int failures = 0;
static void check(bool ok, int midi, const char* what) {
  if (!ok) { std::printf("FAIL  note %d: %s\n", midi, what); ++failures; }
}

struct Response { double hole, radiated; };   // per Pa of drive

static Response response(const flute::AirColumn& c, double hz) {
  const std::complex<double> s(0, 2 * M_PI * hz);
  std::complex<double> hole = 0, radiated = 0;
  for (int i = 0; i < c.modeCount; ++i) {
    const auto& m = c.modes[i];
    const double w = 2 * M_PI * m.hz;
    const auto z = m.strength / (w * w + s * s + s * w / m.q);
    hole += z * s;
    radiated += z * s * m.fromVelocity + z * w * m.fromDisplacement;
  }
  return {std::abs(hole), std::abs(radiated)};
}

int main(int argc, char** argv) {
  const std::string root = argc > 1 ? argv[1] : ".";
  int expected = flute::kLowestNote;
  for (const auto& c : flute::kAirColumns) {
    const double f = 440 * std::exp2((c.midi - 69) / 12.0);
    check(c.midi == expected++, c.midi, "every semitone, in order");
    check(c.modeCount >= 15 && c.modeCount <= 32, c.midi, "enough resonances");
    check(c.distance > 0.8 && c.distance < 1.25 && c.thickness > 0.8 && c.thickness < 1.25, c.midi, "small corrections to the lips");
    double nearest = 1e9;
    for (int i = 0; i < c.modeCount; ++i) {
      const auto& m = c.modes[i];
      check(m.strength > 0 && m.q >= 3 && m.q <= 90, c.midi, "every resonance takes energy and dies away");
      check(i == 0 || m.hz > c.modes[i - 1].hz, c.midi, "resonances rise in frequency");
      check(m.bend < 5 && m.bend > -150, c.midi, "more cover lowers a resonance, by a semitone or so at most");
      nearest = std::min(nearest, std::abs(1200 * std::log2(m.hz / f)));
    }
    check(nearest < 60, c.midi, "a resonance sits at the note");
    // The open holes only add to what the embouchure radiates: 0 to 12 dB at the note.
    const auto r = response(c, f);
    const double more = 20 * std::log10(r.radiated / r.hole);
    check(more > -1 && more < 12, c.midi, "the open holes add to the sound at the note");
  }
  check(expected == flute::kHighestNote + 1, flute::kHighestNote, "the table reaches the top note");

  std::ifstream notes(root + "/tests/reference/notes.csv");
  std::string line;
  int rows = 0;
  while (std::getline(notes, line)) {
    int midi = 0;
    char loudness[4] = "", start[12] = "";
    double hz = 0;
    if (std::sscanf(line.c_str(), "%d,%3[^,],%11[^,],%lf", &midi, loudness, start, &hz) != 4) continue;
    ++rows;
    const double cents = 1200 * std::log2(hz / (440 * std::exp2((midi - 69) / 12.0)));
    check(std::abs(cents) < 45, midi, "the reference is the right note");
  }
  check(rows == 3 * (flute::kHighestNote - flute::kLowestNote + 1), 0, "a reference for every note at pp, mf and ff");

  if (!failures) std::printf("OK: %d fingerings, %d reference notes\n", expected - flute::kLowestNote, rows);
  return failures != 0;
}
