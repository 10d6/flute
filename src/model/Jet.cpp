#include "Jet.h"

namespace flute {

// tanh from a table of values and slopes, within 1e-9 of it.
namespace {
struct TanhTable {
  static constexpr int kSteps = 64, kEnd = 11;
  struct Point { double value, slope; };
  std::array<Point, kSteps * kEnd + 2> points;
  TanhTable() {
    for (std::size_t i = 0; i < points.size(); ++i) {
      const double t = std::tanh(static_cast<double>(i) / kSteps);
      points[i] = {t, (1 - t * t) / kSteps};
    }
  }
};
const TanhTable tanhTable;

inline double quickTanh(double x) {
  const double size = std::abs(x) * TanhTable::kSteps;
  if (!(size < TanhTable::kSteps * TanhTable::kEnd)) return x < 0 ? -1 : 1;
  const auto i = static_cast<std::size_t>(size);
  const double t = size - static_cast<double>(i);
  const auto &a = tanhTable.points[i], &b = tanhTable.points[i + 1];
  const double d = b.value - a.value, y = a.value + t * (a.slope + t * (3 * d - 2 * a.slope - b.slope + t * (a.slope + b.slope - 2 * d)));
  return x < 0 ? -y : y;
}

// A normal random number from one even one: how far along the bell curve that part of it reaches.
struct NormalTable {
  static constexpr int kSteps = 1024;
  std::array<float, kSteps + 1> points;
  NormalTable() {
    double square = 0;
    for (int i = 0; i <= kSteps; ++i) {
      const double part = std::clamp(static_cast<double>(i) / kSteps, 0.2 / kSteps, 1 - 0.2 / kSteps);
      double low = -6, high = 6;
      for (int k = 0; k < 50; ++k) {
        const double middle = 0.5 * (low + high);
        (0.5 * std::erfc(-middle / std::sqrt(2.0)) < part ? low : high) = middle;
      }
      points[static_cast<std::size_t>(i)] = static_cast<float>(low);
    }
    for (std::size_t i = 0; i < kSteps; ++i) square += (points[i] * points[i] + points[i] * points[i + 1] + points[i + 1] * points[i + 1]) / 3.0 / kSteps;
    for (auto& p : points) p = static_cast<float>(p / std::sqrt(square));
  }
};
const NormalTable normalTable;

inline double quickNormal(Random& random) {
  const double x = random.uniform() * NormalTable::kSteps;
  const auto i = static_cast<std::size_t>(x);
  return normalTable.points[i] + (x - static_cast<double>(i)) * (normalTable.points[i + 1] - normalTable.points[i]);
}
}  // namespace

void Jet::setRate(double r) {
  rate = r;
  step = std::clamp(static_cast<int>(std::lround(kStep * r / 176400)), 4, kStep);
  rushKeep = std::exp(-2 * kPi * 700 / r);
  rushLowKeep = std::exp(-2 * kPi * 250 / r);
  // White noise of size 1 comes out of the two low-passes at about this size.
  const double g = 1 - rushKeep, k2 = rushKeep * rushKeep;
  rushScale = 1 / std::sqrt(g * g * g * g * (1 + k2) / ((1 - k2) * (1 - k2) * (1 - k2)));
  edgeKeep = 1 - std::exp(-2 * kPi * kEdgeHz / r);
  puffCount = std::clamp(static_cast<int>(std::lround(12 * r / 176400)), 1, static_cast<int>(puffs.size()));
}

void Jet::start(const AirColumn& column, const Hold& hold, double r, std::uint32_t seed) {
  on = 0;
  fade = 1;
  columns[0].begin(column, r);
  past.fill(0);
  puffs.fill(0);
  puffAt = 0;
  rush1 = rush2 = rushLow = 0;
  edge1 = edge2 = flipped = puffSum = nudgePhase = velocity = pushed = lastArrived = 0;
  now = 0;
  lastCentre = -1;
  first = true;
  random.seed(seed);
  tune(columns[0], hold.cover);
  shapeKernel(hold);
  drive = driveFor(hold);
}

void Jet::Column::begin(const AirColumn& column, double r) {
  air = &column;
  ratio = r;
  slots = (column.modeCount + kLanes - 1) / kLanes * kLanes;
  for (Bank* b : {&xx, &xz, &xp, &zx, &zz, &zp, &x, &z, &outX, &outZ, &openX, &openZ}) b->fill(0);
  tunedCover = anchorCover = 1e9;
  anchorRatio = r;
  for (Bank* b : {&bend, &turn, &decay, &cosine, &sine, &shrink, &slant, &lean, &pushX, &pushZ}) b->fill(0);
  mostBend = 0;
  for (int m = 0; m < column.modeCount; ++m) {
    const auto& mode = column.modes[m];
    const auto k = static_cast<std::size_t>(m);
    bend[k] = static_cast<float>(mode.bend);
    mostBend = std::max(mostBend, std::abs(mode.bend));
    outX[k] = static_cast<float>(mode.fromVelocity);
    outZ[k] = static_cast<float>(mode.fromDisplacement);
    openX[k] = static_cast<float>(mode.holesFromVelocity);
    openZ[k] = static_cast<float>(mode.holesFromDisplacement);
  }
}

void Jet::change(const AirColumn& column, double r, double seconds) {
  on = 1 - on;
  columns[on].begin(column, r);
  fade = 0;
  fadeStep = 1 / std::max(seconds * rate, 1.0);
}

Jet::Column::Sound Jet::Column::step(float pressure) {
  const F4 p = F4::all(pressure);
  F4 v = F4::all(0), r = v, o = v;
  for (std::size_t k = 0; k < static_cast<std::size_t>(slots); k += kLanes) {
    const F4 wasX = F4::load(&x[k]), wasZ = F4::load(&z[k]);
    const F4 newX = F4::load(&xx[k]) * wasX + F4::load(&xz[k]) * wasZ + F4::load(&xp[k]) * p;
    const F4 newZ = F4::load(&zx[k]) * wasX + F4::load(&zz[k]) * wasZ + F4::load(&zp[k]) * p;
    newX.store(&x[k]);
    newZ.store(&z[k]);
    v = v + newX;
    r = r + F4::load(&outX[k]) * newX + F4::load(&outZ[k]) * newZ;
    o = o + F4::load(&openX[k]) * newX + F4::load(&openZ[k]) * newZ;
  }
  return {sum(v), sum(r), sum(o)};
}

Jet::Drive Jet::driveFor(const Hold& h) const {
  const double speed = std::sqrt(2 * std::max(h.pressure, 0.05) / kAirDensity), b = kJetHalfWidth * h.thickness;
  Drive d;
  d.delay = h.distance / (kWaveSpeed * speed) * rate;
  d.bend = h.thickness / speed * std::exp(kGrowth * h.distance / h.thickness) / b;
  const double edge = 4 / kPi * std::sqrt(2 * h.thickness * h.distance);
  d.push = h.width * kAirDensity * edge * b * speed / h.distance * rate;
  d.aim = h.offset;
  d.nudge = h.nudge;
  d.rush = h.rush;
  d.hiss = h.hiss;
  d.edge = h.edge;
  return d;
}

// The lips' cover and the tuning move the resonances: each one's frequency by exp(l), its damping with it.
void Jet::tune(Column& c, double cover) {
  if (cover == c.tunedCover && c.ratio == c.tunedRatio) return;
  c.tunedCover = cover;
  c.tunedRatio = c.ratio;
  double all = std::log(c.ratio / c.anchorRatio), each = std::log(2.0) / 1200 * (cover - c.anchorCover);
  if (!(std::abs(all) + std::abs(each) * c.mostBend < 0.02)) {
    c.anchor(cover, rate);
    all = each = 0;
  }
  const F4 one = F4::all(1), half_ = F4::all(0.5f), sixth = F4::all(1.f / 6), a = F4::all(static_cast<float>(all)), b = F4::all(static_cast<float>(each)), zero = F4::all(0);
  for (std::size_t k = 0; k < static_cast<std::size_t>(c.slots); k += kLanes) {
    const F4 l = a + b * F4::load(&c.bend[k]), l2 = half_ * l * l, l3 = sixth * l * l * l;
    const F4 more = l + l2 + l3, less = one - l + l2 - l3;             // exp(l) - 1, exp(-l)
    const F4 t = F4::load(&c.turn[k]) * more, t2 = t * t, d = F4::load(&c.decay[k]) * more;
    const F4 cosT = one - half_ * t2, sinT = t - sixth * t * t2;
    const F4 e = F4::load(&c.shrink[k]) * (one - d + half_ * d * d);
    const F4 cs = e * (F4::load(&c.cosine[k]) * cosT - F4::load(&c.sine[k]) * sinT), sn = e * (F4::load(&c.sine[k]) * cosT + F4::load(&c.cosine[k]) * sinT);
    const F4 slanted = F4::load(&c.slant[k]) * sn, leaning = F4::load(&c.lean[k]) * sn, zz = cs + slanted;
    (cs - slanted).store(&c.xx[k]);
    (zero - leaning).store(&c.xz[k]);
    (F4::load(&c.pushX[k]) * sn * less).store(&c.xp[k]);
    leaning.store(&c.zx[k]);
    zz.store(&c.zz[k]);
    (F4::load(&c.pushZ[k]) * (one - zz) * less).store(&c.zp[k]);
  }
}

void Jet::Column::anchor(double cover, double rate) {
  anchorCover = cover;
  anchorRatio = ratio;
  const double dt = 1 / rate;
  for (int m = 0; m < air->modeCount; ++m) {
    const auto& mode = air->modes[m];
    const auto k = static_cast<std::size_t>(m);
    const double w = 2 * kPi * mode.hz * ratio * std::exp2(mode.bend * cover / 1200), g = w / (2 * mode.q), wd = std::sqrt(w * w - g * g);
    turn[k] = static_cast<float>(wd * dt);
    decay[k] = static_cast<float>(g * dt);
    cosine[k] = static_cast<float>(std::cos(wd * dt));
    sine[k] = static_cast<float>(std::sin(wd * dt));
    shrink[k] = static_cast<float>(std::exp(-g * dt));
    slant[k] = static_cast<float>(g / wd);
    lean[k] = static_cast<float>(w / wd);          // z is kept times w, so that both states are velocities of the same size
    pushX[k] = static_cast<float>(mode.strength / wd);
    pushZ[k] = static_cast<float>(mode.strength / w);
  }
}

// The smoothing: a bell curve, wider for slow and thick jets. By recurrence, since
// it changes with every step.
void Jet::shapeKernel(const Hold& h) {
  const double speed = std::sqrt(2 * std::max(h.pressure, 0.05) / kAirDensity);
  double spread = std::sqrt(2 * kGrowth * h.distance / h.thickness) * h.thickness / (2 * kPi * kGrowthStops * speed) * rate;
  const double delay = h.distance / (kWaveSpeed * speed) * rate;
  // Nothing can arrive before it is sent, and the past kept here ends somewhere:
  // both only matter in the first moments of a note, when the jet is slow.
  half = std::min({static_cast<int>(3.5 * std::max(spread, 0.5)) + 1, static_cast<int>(delay) - 1, kMost / 2 - 2});
  half = std::max(half, 0);
  spread = std::clamp(spread, 0.5, (half + 1) / 2.0 + 0.5);
  const double q = 1 / (spread * spread);
  float* const middle = kernel.data() + half;
  alignas(16) float first[4], ratio[4];
  for (int i = 0; i < 4; ++i) {
    first[i] = static_cast<float>(std::exp(-0.5 * q * i * i));
    ratio[i] = static_cast<float>(std::exp(-0.5 * q * (8 * i + 16)));      // to the one four further on
  }
  F4 value = F4::load(first), down = F4::load(ratio);
  const F4 faster = F4::all(static_cast<float>(std::exp(-16 * q)));
  for (int i = 0; i <= half; i += 4) {
    value.store(middle + i);
    value = value * down;
    down = down * faster;
  }
  double total = 0;
  for (int i = 1; i <= half; ++i) total += middle[i];
  const float scale = static_cast<float>(1 / (1 + 2 * total));
  for (int i = 0; i <= half; ++i) middle[i] = middle[-i] = middle[i] * scale;
  lastCentre = -1;
}

// The hole's velocity around one past sample, smoothed.
double Jet::arriving(std::int64_t centre) const {
  if (centre + half < 0) return 0;
  const float* v = past.data() + ((centre - half) & (kMost - 1));
  return dot(kernel.data(), v, 2 * half + 1);
}

void Jet::run(const Hold& to, double* radiated, double* hole, double* open) {
  tune(columns[on], to.cover);
  if (changing()) tune(columns[1 - on], to.cover);
  shapeKernel(to);
  const Drive goal = driveFor(to);
  const double part = 1.0 / step;
  const Drive slope{(goal.delay - drive.delay) * part, (goal.bend - drive.bend) * part, (goal.push - drive.push) * part,
                    (goal.aim - drive.aim) * part, (goal.nudge - drive.nudge) * part,
                    (goal.rush - drive.rush) * part, (goal.hiss - drive.hiss) * part, (goal.edge - drive.edge) * part};
  const bool nudged = goal.nudge != 0 || drive.nudge != 0;
  const double loss = 0.5 * kAirDensity / (kVortexLoss * kVortexLoss), breath = kBreathNoise / kJetHalfWidth * noise, puffScale = 1 / std::sqrt(static_cast<double>(puffCount));

  for (int i = 0; i < step; ++i) {
    drive.delay += slope.delay;
    drive.bend += slope.bend;
    drive.push += slope.push;
    drive.aim += slope.aim;
    drive.edge += slope.edge;

    // What left the lips `delay` ago, between two samples. The second of them
    // is the first of the next sample's, so only one is new each time.
    const double from = static_cast<double>(now) - std::clamp(drive.delay, half + 1.0, static_cast<double>(kMost - half - 2));
    const std::int64_t centre = static_cast<std::int64_t>(std::floor(from));
    const double between = from - static_cast<double>(centre);
    const double a = centre == lastCentre ? lastArrived : arriving(centre);
    lastArrived = arriving(centre + 1);
    lastCentre = centre + 1;
    double bent = drive.bend * (a + (lastArrived - a) * between);

    if (noise > 0) {
      auto& oldest = puffs[static_cast<std::size_t>(puffAt)];
      const double fresh = quickNormal(random);
      puffSum += fresh - oldest;
      oldest = fresh;
      puffAt = puffAt + 1 == puffCount ? 0 : puffAt + 1;
      rush1 = fresh + (rush1 - fresh) * rushKeep;
      rush2 = rush1 + (rush2 - rush1) * rushKeep;
      rushLow = rush2 + (rushLow - rush2) * rushLowKeep;
      drive.rush += slope.rush;
      drive.hiss += slope.hiss;
      bent += breath * (drive.hiss * puffScale * puffSum + drive.rush * rushScale * (rush2 - rushLow));
    }

    if (nudged) {
      drive.nudge += slope.nudge;
      nudgePhase += nudgeStep;
      bent += drive.nudge * std::sin(nudgePhase);
    }

    const double push = drive.push * quickTanh(bent - drive.aim);
    double p = first ? 0 : push - pushed;
    pushed = push;
    p -= loss * velocity * std::abs(velocity);

    Column::Sound sound = columns[on].step(static_cast<float>(p));
    if (fade < 1) {
      // Both are driven by the same pressure while one takes over from the other.
      const Column::Sound last = columns[1 - on].step(static_cast<float>(p));
      const double part = 0.5 - 0.5 * std::cos(kPi * fade);
      sound.hole = last.hole + (sound.hole - last.hole) * part;
      sound.radiated = last.radiated + (sound.radiated - last.radiated) * part;
      sound.open = last.open + (sound.open - last.open) * part;
      fade = std::min(fade + fadeStep, 1.0);
    }
    velocity = sound.hole;
    // The jet switching sides of the edge is heard by itself too, at the lips. It switches
    // more sharply than its push on the air column shows, so this has the overtones
    // that the tube's resonances leave out. It drives nothing.
    const double flips = drive.push * quickTanh(kEdgeSharpness * (bent - drive.aim)), change = first ? 0 : flips - flipped;
    flipped = flips;
    edge1 += (change - edge1) * edgeKeep;
    const double once = change - edge1;
    edge2 += (once - edge2) * edgeKeep;
    const double direct = drive.edge * (once - edge2);
    first = false;
    radiated[i] = sound.radiated - direct;
    if (hole) hole[i] = velocity - direct;
    if (open) open[i] = sound.open;
    ++now;
    const auto at = static_cast<std::size_t>(now & (kMost - 1));
    past[at] = past[at + kMost] = static_cast<float>(velocity);
  }
  drive = goal;
}

double Jet::energy() const {
  double sum = 0;
  for (const Column& c : columns)
    if (&c == &columns[on] || changing())
      for (std::size_t k = 0; k < static_cast<std::size_t>(c.slots); ++k) sum += static_cast<double>(c.x[k]) * c.x[k] + static_cast<double>(c.z[k]) * c.z[k];
  return sum;
}

}  // namespace flute
