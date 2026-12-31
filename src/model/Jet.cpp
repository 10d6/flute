#include "Jet.h"

namespace flute {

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
  tunedCover = 1e9;
}

void Jet::change(const AirColumn& column, double r, double seconds) {
  on = 1 - on;
  columns[on].begin(column, r);
  fade = 0;
  fadeStep = 1 / std::max(seconds * rate, 1.0);
}

Jet::Column::Sound Jet::Column::step(double p) {
  double v[kLanes] = {}, r[kLanes] = {}, o[kLanes] = {};
  for (int m = 0; m < slots; m += kLanes)
    for (int l = 0; l < kLanes; ++l) {
      const auto k = static_cast<std::size_t>(m + l);
      const double newX = xx[k] * x[k] + xz[k] * z[k] + xp[k] * p;
      z[k] = zx[k] * x[k] + zz[k] * z[k] + zp[k] * p;
      x[k] = newX;
      v[l] += newX;
      r[l] += outX[k] * newX + outZ[k] * z[k];
      o[l] += openX[k] * newX + openZ[k] * z[k];
    }
  return {v[0] + v[1] + v[2] + v[3], r[0] + r[1] + r[2] + r[3], o[0] + o[1] + o[2] + o[3]};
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

// The lips' cover and the tuning move the resonances.
void Jet::tune(Column& c, double cover) {
  if (cover == c.tunedCover && c.ratio == c.tunedRatio) return;
  c.tunedCover = cover;
  c.tunedRatio = c.ratio;
  const double dt = 1 / rate;
  for (int m = 0; m < c.air->modeCount; ++m) {
    const auto& mode = c.air->modes[m];
    const auto k = static_cast<std::size_t>(m);
    const double w = 2 * kPi * mode.hz * c.ratio * std::exp2(mode.bend * cover / 1200), g = w / (2 * mode.q), wd = std::sqrt(w * w - g * g);
    const double e = std::exp(-g * dt), cs = std::cos(wd * dt), sn = std::sin(wd * dt);
    // z is kept times w, so that both states are velocities of the same size.
    c.xx[k] = e * (cs - g / wd * sn);
    c.xz[k] = -e * w / wd * sn;
    c.xp[k] = mode.strength * e * sn / wd;
    c.zx[k] = e * w / wd * sn;
    c.zz[k] = e * (cs + g / wd * sn);
    c.zp[k] = mode.strength / w * (1 - c.zz[k]);
    c.outX[k] = mode.fromVelocity;
    c.outZ[k] = mode.fromDisplacement;
    c.openX[k] = mode.holesFromVelocity;
    c.openZ[k] = mode.holesFromDisplacement;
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
  double value = 1, down = std::exp(-0.5 * q), sum = 1;
  const double faster = std::exp(-q);
  kernel[static_cast<std::size_t>(half)] = 1;
  for (int i = 1; i <= half; ++i) {
    value *= down;
    down *= faster;
    kernel[static_cast<std::size_t>(half - i)] = kernel[static_cast<std::size_t>(half + i)] = static_cast<float>(value);
    sum += 2 * value;
  }
  for (int i = 0; i <= 2 * half; ++i) kernel[static_cast<std::size_t>(i)] /= static_cast<float>(sum);
  lastCentre = -1;
}

// The hole's velocity around one past sample, smoothed.
double Jet::arriving(std::int64_t centre) const {
  if (centre + half < 0) return 0;
  const float* v = past.data() + ((centre - half) & (kMost - 1));
  const float* k = kernel.data();
  const int n = 2 * half + 1;
  float a = 0, b = 0, c = 0, d = 0;       // four sums, so that it can run four at a time
  int i = 0;
  for (; i + 4 <= n; i += 4) {
    a += k[i] * v[i];
    b += k[i + 1] * v[i + 1];
    c += k[i + 2] * v[i + 2];
    d += k[i + 3] * v[i + 3];
  }
  for (; i < n; ++i) a += k[i] * v[i];
  return (a + b) + (c + d);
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
      const double fresh = random.normal();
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

    const double push = drive.push * std::tanh(bent - drive.aim);
    double p = first ? 0 : push - pushed;
    pushed = push;
    p -= loss * velocity * std::abs(velocity);

    Column::Sound sound = columns[on].step(p);
    if (fade < 1) {
      // Both are driven by the same pressure while one takes over from the other.
      const Column::Sound last = columns[1 - on].step(p);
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
    const double flips = drive.push * std::tanh(kEdgeSharpness * (bent - drive.aim)), change = first ? 0 : flips - flipped;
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
      for (std::size_t k = 0; k < static_cast<std::size_t>(c.slots); ++k) sum += c.x[k] * c.x[k] + c.z[k] * c.z[k];
  return sum;
}

}  // namespace flute
