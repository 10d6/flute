#include "Jet.h"

namespace flute {

void Jet::setRate(double r) {
  rate = r;
  step = std::clamp(static_cast<int>(std::lround(kStep * r / 176400)), 4, kStep);
  puffCount = std::clamp(static_cast<int>(std::lround(12 * r / 176400)), 1, static_cast<int>(puffs.size()));
}

void Jet::start(const AirColumn& column, const Hold& hold, double r, std::uint32_t seed) {
  air = &column;
  ratio = r;
  slots = (column.modeCount + kLanes - 1) / kLanes * kLanes;
  for (Bank* b : {&xx, &xz, &xp, &zx, &zz, &zp, &x, &z, &outX, &outZ}) b->fill(0);
  past.fill(0);
  puffs.fill(0);
  puffAt = 0;
  puffSum = velocity = pushed = lastArrived = 0;
  now = 0;
  lastCentre = -1;
  first = true;
  tunedCover = 1e9;
  random.seed(seed);
  tune(hold.cover);
  shapeKernel(hold);
  drive = driveFor(hold);
}

Jet::Drive Jet::driveFor(const Hold& h) const {
  const double speed = std::sqrt(2 * std::max(h.pressure, 0.05) / kAirDensity), b = kJetHalfWidth * h.thickness;
  Drive d;
  d.delay = h.distance / (kWaveSpeed * speed) * rate;
  d.bend = h.thickness / speed * std::exp(kGrowth * h.distance / h.thickness) / b;
  d.edge = 4 / kPi * std::sqrt(2 * h.thickness * h.distance);
  d.push = h.width * kAirDensity * d.edge * b * speed / h.distance * rate;
  d.aim = h.offset;
  d.shake = kBreathNoise / kJetHalfWidth;
  return d;
}

// The lips' cover and the tuning move the resonances.
void Jet::tune(double cover) {
  if (cover == tunedCover && ratio == tunedRatio) return;
  tunedCover = cover;
  tunedRatio = ratio;
  const double dt = 1 / rate;
  for (int m = 0; m < air->modeCount; ++m) {
    const auto& mode = air->modes[m];
    const auto k = static_cast<std::size_t>(m);
    const double w = 2 * kPi * mode.hz * ratio * std::exp2(mode.bend * cover / 1200), g = w / (2 * mode.q), wd = std::sqrt(w * w - g * g);
    const double e = std::exp(-g * dt), c = std::cos(wd * dt), s = std::sin(wd * dt);
    // z is kept times w, so that both states are velocities of the same size.
    xx[k] = e * (c - g / wd * s);
    xz[k] = -e * w / wd * s;
    xp[k] = mode.strength * e * s / wd;
    zx[k] = e * w / wd * s;
    zz[k] = e * (c + g / wd * s);
    zp[k] = mode.strength / w * (1 - zz[k]);
    outX[k] = mode.fromVelocity;
    outZ[k] = mode.fromDisplacement;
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

void Jet::run(const Hold& to, double* radiated, double* hole) {
  tune(to.cover);
  shapeKernel(to);
  const Drive goal = driveFor(to);
  const double part = 1.0 / step;
  const Drive slope{(goal.delay - drive.delay) * part, (goal.bend - drive.bend) * part, (goal.edge - drive.edge) * part,
                    (goal.push - drive.push) * part, (goal.aim - drive.aim) * part, 0};
  const double loss = 0.5 * kAirDensity / (kVortexLoss * kVortexLoss), puffScale = drive.shake * noise / std::sqrt(static_cast<double>(puffCount));

  for (int i = 0; i < step; ++i) {
    drive.delay += slope.delay;
    drive.bend += slope.bend;
    drive.push += slope.push;
    drive.aim += slope.aim;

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
      bent += puffScale * puffSum;
    }

    const double push = drive.push * std::tanh(bent - drive.aim);
    double p = first ? 0 : push - pushed;
    first = false;
    pushed = push;
    p -= loss * velocity * std::abs(velocity);

    double v[kLanes] = {}, r[kLanes] = {};
    for (int m = 0; m < slots; m += kLanes)
      for (int l = 0; l < kLanes; ++l) {
        const auto k = static_cast<std::size_t>(m + l);
        const double newX = xx[k] * x[k] + xz[k] * z[k] + xp[k] * p;
        z[k] = zx[k] * x[k] + zz[k] * z[k] + zp[k] * p;
        x[k] = newX;
        v[l] += newX;
        r[l] += outX[k] * newX + outZ[k] * z[k];
      }
    velocity = v[0] + v[1] + v[2] + v[3];
    radiated[i] = r[0] + r[1] + r[2] + r[3];
    if (hole) hole[i] = velocity;
    ++now;
    const auto at = static_cast<std::size_t>(now & (kMost - 1));
    past[at] = past[at + kMost] = static_cast<float>(velocity);
  }
  drive = goal;
}

double Jet::energy() const {
  double sum = 0;
  for (std::size_t k = 0; k < static_cast<std::size_t>(slots); ++k) sum += x[k] * x[k] + z[k] * z[k];
  return sum;
}

}  // namespace flute
