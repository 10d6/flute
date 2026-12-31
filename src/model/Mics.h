// A pair of microphones somewhere around the flute, after 10d6/horn's.
//
// A flute sounds from two places at once: the hole at the lips, and the first open
// holes, about half a wavelength down the tube. For the lowest register both are equally loud. They push
// together at the note's odd harmonics and against each other at its even ones, so
// what reaches a microphone depends on how much further it is from one than from the other: square to
// the flute the even harmonics nearly cancel, off its ends the odd ones do. Each
// microphone hears both, each at its own distance and time, and the lips with the player's head behind them.
//
// The place is given as in 10d6/horn and 10d6/string-model: an angle round the
// player (0 in front, 90 on the player's left, 180 behind), a height as an angle, and a
// distance, all as seen from a point on the flute that the microphones aim at.
//
// The flute points to the player's right, a little forward and down.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>

#include "HeadDirections.h"

namespace flute {

struct Place {
  double angle = -30, height = 10, distance = 1.5;   // degrees, degrees, m
  double aim = 0.35;                                 // from the lips (0) to the foot (1)
  double spacing = 0.5;                              // m between the two
  double turn = 0, tilt = 0;                         // the player's sway, degrees
  double seat = 0;                                   // m to the right of where the mics aim, as they see it
};

// The same for every note, so worked out once for them all.
class View {
 public:
  static constexpr double kReference = 1.5;             // m: where the flute is at its own level
  static constexpr double kFluteAngle = -78, kFluteHeight = -12, kLength = 0.65;   // degrees, degrees, m from the lips to the foot
  static constexpr double kNearest = 0.2, kFarthest = 10;   // m
  static constexpr double kSpeed = 343.4;                   // m/s

  View() { set({}); }
  explicit View(const Place& p) { set(p); }

  void set(const Place& p) {
    axis = direction(kFluteAngle + p.turn, kFluteHeight + p.tilt);
    const Vector view = direction(p.angle, p.height), face = direction(p.turn, p.tilt);
    const double a = radians(p.angle), r = std::clamp(p.distance, kNearest, kFarthest), aim = std::clamp(p.aim, 0.0, 1.0) * kLength;
    const Vector across = {-std::sin(a), std::cos(a), 0};       // level, and square to the view
    power = 0;
    nearest = 1e9;
    for (std::size_t e = 0; e < 2; ++e) {
      // Facing the player, the left microphone is on the left.
      const double s = (e == 0 ? -0.5 : 0.5) * p.spacing - p.seat;
      mic[e] = {axis.x * aim + view.x * r + across.x * s, axis.y * aim + view.y * r + across.y * s, axis.z * aim + view.z * r};
      const double lips = distance(e, 0);
      const Vector h = {mic[e].x + kHeadBehind * face.x, mic[e].y + kHeadBehind * face.y, mic[e].z + kHeadBehind * face.z};
      const double off = std::acos(std::clamp(dot(h, face) / std::sqrt(dot(h, h)), -1.0, 1.0)) * 180 / 3.14159265358979323846;
      const double y = std::min(off / 180 * (kDirections - 1), kDirections - 1.001);
      const int i = static_cast<int>(y);
      const double t = y - i;
      const Direction &from = kHeadDirections[i], &to = kHeadDirections[i + 1];
      for (std::size_t k = 0; k < 4; ++k) shelves[e][k] = static_cast<float>(std::pow(10, (from.shelves[k] + (to.shelves[k] - from.shelves[k]) * t) / 20));
      const double nl = level(lips), nh = level(distance(e, kUsual));
      power += kTogether * 0.25 * (nl * nl * (from.power + (to.power - from.power) * t) + nh * nh);
      const double along = std::clamp(dot(mic[e], axis), 0.0, kLength);
      nearest = std::min(nearest, distance(e, along));
    }
  }

  // From a point on the flute, x m from the lips.
  double distance(std::size_t ear, double x) const {
    const Vector d = {mic[ear].x - axis.x * x, mic[ear].y - axis.y * x, mic[ear].z - axis.z * x};
    return std::sqrt(dot(d, d));
  }
  // Seconds after the first sound to reach either microphone from anywhere on the flute.
  double lag(double metres) const { return std::max(metres - nearest, 0.0) / kSpeed; }
  // A hole isn't a point: close to it the level stops rising.
  static double level(double d) { return std::sqrt((kReference * kReference + kNear * kNear) / (d * d + kNear * kNear)); }

  std::array<std::array<float, 4>, 2> shelves{};
  double power = 1;    // about, of the direct sound against the flute's own at kReference

 private:
  static constexpr double kHeadBehind = 0.1;   // m from the lips' hole to the middle of the head
  static constexpr double kNear = 0.05, kUsual = 0.4;   // m
  static constexpr double kTogether = 1.58;             // the open holes help each other, which `whole` leaves out: 2 dB, measured over 11 places
  struct Vector { double x, y, z; };
  static double dot(const Vector& a, const Vector& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
  static double radians(double degrees) { return degrees * 3.14159265358979323846 / 180; }
  static Vector direction(double angle, double height) {
    const double a = radians(angle), h = radians(height);
    return {std::cos(h) * std::cos(a), std::cos(h) * std::sin(a), std::sin(h)};
  }
  Vector axis{}, mic[2]{};
  double nearest = 0;
};

// What the pair hears of one flute.
class Mics {
 public:
  void prepare(double sampleRate) {
    rate = sampleRate;
    follow = static_cast<float>(1 - std::exp(-1 / (0.02 * rate)));
    change = static_cast<float>(1 / (0.012 * rate));            // as long as the fingers take
    for (std::size_t k = 0; k < 4; ++k) {
      const double g = std::tan(3.14159265358979323846 * std::min(kShelfHz[k], 0.45 * rate) / rate);
      low[k] = static_cast<float>(g / (1 + g));
    }
    reset();
  }
  void reset() {
    lipsPast.fill(0);
    holesPast.fill(0);
    at = 0;
    for (auto& e : ears) e = {};
    fresh = true;
    fade = 1;
  }

  // Where they are now, and where the open holes are. The microphones glide there. The holes don't
  // move, others open: one place gives way to the other, or a slur would bend the pitch.
  void place(const View& view, double holesAt) {
    const bool other = !fresh && holesAt != holes;
    if (other) fade = 0;
    holes = holesAt;
    for (std::size_t e = 0; e < 2; ++e) {
      Ear& ear = ears[e];
      const double lips = view.distance(e, 0), far = view.distance(e, holesAt);
      if (other) ear.last = ear.open;
      ear.lips.goal = {static_cast<float>(View::level(lips)), static_cast<float>(view.lag(lips) * rate)};
      ear.open.goal = {static_cast<float>(View::level(far)), static_cast<float>(view.lag(far) * rate)};
      if (other || fresh) ear.open.now = ear.open.goal;
      ear.shelvesGoal = view.shelves[e];
      if (fresh) {
        ear.lips.now = ear.lips.goal;
        ear.last = ear.open;
        ear.shelves = ear.shelvesGoal;
      }
    }
    fresh = false;
  }

  void process(const float* lips, const float* open, float* left, float* right, int frames) {
    for (int i = 0; i < frames; ++i) {
      at = (at + 1) & (kPast - 1);
      lipsPast[static_cast<std::size_t>(at)] = lips[i];
      holesPast[static_cast<std::size_t>(at)] = open[i];
      left[i] = hear(ears[0]);
      right[i] = hear(ears[1]);
      if (fade < 1) fade = std::min(fade + change, 1.f);
    }
  }

 private:
  static constexpr int kPast = 2048;       // 10 ms at 192 kHz: more than the flute's length and the widest pair need
  using Past = std::array<float, kPast>;

  struct Path {
    struct Way { float level = 0, delay = 0; } goal, now;
    void step(float k) {
      now.level += (goal.level - now.level) * k;
      now.delay += (goal.delay - now.delay) * k;
    }
  };
  struct Ear {
    Path lips, open, last;                       // last: the holes that were open before
    std::array<float, 4> shelvesGoal{}, shelves{}, memory{};
  };

  // Between samples: a cubic through four of them. One sample late at least.
  float read(const Past& past, float delay) const {
    const float d = std::clamp(delay, 0.f, static_cast<float>(kPast - 5)) + 1;
    const int n = static_cast<int>(d);
    const float t = d - static_cast<float>(n);
    const auto ago = [&](int k) { return past[static_cast<std::size_t>((at - k) & (kPast - 1))]; };
    const float a = ago(n - 1), b = ago(n), c = ago(n + 1), f = ago(n + 2);
    return b + 0.5f * t * (c - a + t * (2 * a - 5 * b + 4 * c - f + t * (3 * (b - c) + f - a)));
  }

  float hear(Ear& e) {
    e.lips.step(follow);
    e.open.step(follow);
    float x = read(lipsPast, e.lips.now.delay);
    for (std::size_t k = 0; k < 4; ++k) {
      e.shelves[k] += (e.shelvesGoal[k] - e.shelves[k]) * follow;
      const float v = (x - e.memory[k]) * low[k], slow = v + e.memory[k];
      e.memory[k] = slow + v;
      x = slow + e.shelves[k] * (x - slow);
    }
    float y = e.open.now.level * read(holesPast, e.open.now.delay);
    if (fade < 1) {
      const float before = e.last.now.level * read(holesPast, e.last.now.delay);
      y = before + (y - before) * fade;
    }
    return x * e.lips.now.level + y;
  }

  double rate = 48000, holes = 0;
  float follow = 0, change = 0, fade = 1;
  std::array<float, 4> low{};
  Past lipsPast{}, holesPast{};
  int at = 0;
  std::array<Ear, 2> ears{};
  bool fresh = true;
};

}  // namespace flute
