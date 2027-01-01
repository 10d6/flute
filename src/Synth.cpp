// Concert Flute: the synthkit side. The flute itself is in src/model/.
#include <synthkit/synth.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

#include "model/Flute.h"
#include "model/Mics.h"

using namespace sk;

struct ConcertFlute;

// One player. There is no kit envelope: the breath and the jet shape the note.
//
// A tongued note starts on a flute of its own while the last one rings out, so
// nothing clicks. A slurred one goes on with the same flute: the fingers move
// and the breath doesn't stop.
struct Player : Voice {
  Player(ConcertFlute& s, std::size_t n) : synth(s), chair(n) {}

  void prepare(const PrepareInfo& info) override;
  void start(const NoteOn& n, const StartInfo& s) override;
  void release() override {
    held = false;
    sinceRelease = 0;
  }
  void renderPart(VoiceContext& ctx, Buffer& out, int from, int frames);
  void render(VoiceContext& ctx, Buffer& out) override;
  bool active() const override;

  ConcertFlute& synth;
  const std::size_t chair;      // which of the synth's voices this is

  struct Instrument {
    flute::Flute flute;
    flute::Mics mics;
    float near = 1;             // how much of it is heard through the mics: 0 or 1, or on the way
    float gain = 0, fade = 0;   // fade: how much the gain drops per sample, once replaced
  };
  std::array<Instrument, 3> instruments;
  int playing = -1;             // which one has the note
  bool held = false, waiting = false, slurred = false;
  int target = 72;              // the key's note
  int note = 72;                // the fingering: the nearest semitone to the key's pitch
  bool gliding = false;         // the fingers run through the notes on the way
  float velocity = 0;
  // Players aren't machines: with `player.loose` each has a tuning, a strength, a sense of time, a vibrato and
  // a sound of their own, and no note of theirs is quite like the last.
  bool fresh = false;
  int next = 60;                                   // the note asked for, when this player gets there
  int lag = 0, elapsed = 0, sinceRelease = 0;      // samples: how late this note comes (and ends), and how long ago the keys moved
  double tuning = 0, nextTuning = 0, stronger = 0, faster = 1, deeper = 1, brighter = 1, airier = 1, lastRatio = 1;
  float sampleRate = 48000;
};

struct ConcertFlute : Synth {
  Param dynamics, velLoudness, attack, velAttack, release, steady, wander, overtones, player, loose;
  Param vibratoDepth, vibratoRate, vibratoDelay;
  Param air, puff, flutter, flutterRate, flutterLength, overblow;
  Param micOn, micAim, micAngle, micHeight, micDistance, micWidth, sway, seat;
  Param roomOn, space, amount, decay, damping, predelay;
  Param eqOn, eqHp, eqHpSlope, eqLp, eqLpSlope, eqFreq[dsp::kEqBands], eqGain[dsp::kEqBands], eqQ[dsp::kEqBands];

  void defineParams(ParamBuilder& b) override {
    dynamics = b.add("dynamics").name("Dynamics").range(0, 100).def(50).unit("%").smoothing(30).modulatable().group("Playing")
                .cc(1).cc(2).cc(11);   // mod wheel, breath, expression
    velLoudness = b.add("dynamics.vel").name("Velocity to Loudness").range(0, 100).def(50).unit("%").group("Playing");
    attack = b.add("attack").name("Attack").range(0, 100).def(50).unit("%").group("Playing");
    velAttack = b.add("attack.vel").name("Velocity to Attack").range(0, 100).def(50).unit("%").group("Playing");
    release = b.add("release").name("Release").range(0.05, 0.8).log().def(0.12).unit("s").group("Playing");
    steady = b.add("steady").name("Pitch Correction").range(0, 100).def(50).unit("%").group("Player");
    wander = b.add("wander").name("Wander").range(0, 200).def(100).unit("%").modulatable().group("Player");
    overtones = b.add("overtones").name("Overtones").range(0, 300).def(100).unit("%").modulatable().group("Player");
    player = b.add("player").name("Player").choices({"1", "2", "3", "4", "5", "6", "7", "8"}).def(0).group("Player");
    loose = b.add("player.loose").name("Looseness").range(0, 100).def(0).unit("%").group("Player");
    vibratoDepth = b.add("vibrato.depth").name("Vibrato").range(0, 150).def(70).unit("%").modulatable().group("Vibrato");
    vibratoRate = b.add("vibrato.rate").name("Vibrato Rate").range(3, 8).def(4.8).unit("Hz").modulatable().group("Vibrato");
    vibratoDelay = b.add("vibrato.delay").name("Vibrato Delay").range(0, 2).def(0.35).unit("s").group("Vibrato");
    air = b.add("air").name("Air").range(0, 400).exp(2).def(100).unit("%").modulatable().group("Air");
    puff = b.add("puff").name("Puff").range(0, 100).def(0).unit("%").modulatable().group("Air");
    flutter = b.add("flutter").name("Flutter").range(0, 100).def(0).unit("%").modulatable().group("Techniques");
    flutterRate = b.add("flutter.rate").name("Flutter Rate").range(15, 35).def(25).unit("Hz").modulatable().group("Techniques");
    flutterLength = b.add("flutter.length").name("Flutter Length").range(0.05, flute::kFlutterOn).log().def(0.35).unit("s").group("Techniques");
    overblow = b.add("overblow").name("Overblow").range(0, 100).def(0).unit("%").smoothing(20).modulatable().group("Techniques");

    micOn = b.add("mic.on").name("Mics On").toggle().def(1).group("Mics");
    micAim = b.add("mic.aim").name("Mic Aim").range(0, 100).def(35).unit("%").smoothing(30).modulatable().group("Mics");
    micAngle = b.add("mic.angle").name("Mic Angle").range(-180, 180).def(-30).unit("°").smoothing(30).modulatable().group("Mics");
    micHeight = b.add("mic.elevation").name("Mic Elevation").range(-30, 90).def(10).unit("°").smoothing(30).modulatable().group("Mics");
    micDistance = b.add("mic.distance").name("Mic Distance").range(flute::View::kNearest, flute::View::kFarthest).log().def(1.5).unit("m").smoothing(30).modulatable().group("Mics");
    micWidth = b.add("mic.width").name("Stereo Width").range(0, 100).def(50).unit("%").group("Mics");
    sway = b.add("mic.sway").name("Sway").range(0, 100).def(30).unit("%").group("Mics");
    seat = b.add("mic.seat").name("Seat").range(-5, 5).def(0).unit("m").smoothing(30).group("Mics");
    roomOn = b.add("room.on").name("Room On").toggle().def(1).group("Room");
    std::vector<std::string> spaces;
    for (const auto& room : dsp::kReverbSpaces) spaces.emplace_back(room.name);
    space = b.add("room.space").name("Space").choices(spaces).def(2).group("Room");
    amount = b.add("room.amount").name("Room Amount").range(0, 100).def(30).unit("%").modulatable().group("Room").cc(91);
    decay = b.add("room.decay").name("Room Decay").range(0.25, 4).log().def(1).unit("x").group("Room");
    damping = b.add("room.damping").name("Room Damping").range(0, 100).def(50).unit("%").group("Room");
    predelay = b.add("room.predelay").name("Room Pre-delay").range(0, 100).def(15).unit("ms").group("Room");

    const std::vector<std::string> slopes(std::begin(dsp::kEqSlopeNames), std::end(dsp::kEqSlopeNames));
    eqOn = b.add("eq.on").name("EQ On").toggle().def(0).group("EQ");
    eqHp = b.add("eq.hp").name("EQ High-pass").range(20, 5000).log().def(20).unit("Hz").group("EQ");
    eqHpSlope = b.add("eq.hp.slope").name("EQ High-pass Slope").choices(slopes).def(1).group("EQ");
    eqLp = b.add("eq.lp").name("EQ Low-pass").range(100, 20000).log().def(20000).unit("Hz").group("EQ");
    eqLpSlope = b.add("eq.lp.slope").name("EQ Low-pass Slope").choices(slopes).def(1).group("EQ");
    const struct { const char *id, *name; float hz; } bands[dsp::kEqBands] = {{"low", "Low", 300}, {"mid", "Mid", 1500}, {"high", "High", 5000}};
    for (std::size_t k = 0; k < dsp::kEqBands; ++k) {
      const std::string id = std::string("eq.") + bands[k].id, name = std::string("EQ ") + bands[k].name;
      eqFreq[k] = b.add(id + ".freq").name(name + " Frequency").range(20, 20000).log().def(bands[k].hz).unit("Hz").group("EQ");
      eqGain[k] = b.add(id + ".gain").name(name + " Gain").range(-18, 18).def(0).unit("dB").group("EQ");
      eqQ[k] = b.add(id + ".q").name(name + " Q").range(0.3, 12).log().def(1).group("EQ");
    }
  }

  std::unique_ptr<Voice> makeVoice() override {
    feeds.emplace_back();
    return std::make_unique<Player>(*this, feeds.size() - 1);
  }

  void prepare(const PrepareInfo& info) override;
  void processGlobal(GlobalContext& ctx, Buffer& io) override;

  // Each player is heard through microphones of its own, as each note's holes are somewhere else. The room
  // hears the flute from every side at once, so it gets that by itself, in here.
  struct Feed {
    float last = 0;        // so that it can't end on a step if the kit takes the voice away
    bool fed = false;
  };
  std::vector<Feed> feeds;
  std::array<float, kControlBlock> feed{};
  // The kit turns voices down after `render` (a zone's fade, a stolen voice). It doesn't say by how much, so that
  // is found from what the voices wrote and what came out of it.
  std::array<float, kControlBlock> wrote{}, wroteRight{};
  float kitLevel = 1;
  double swayed = 0;       // s, for the sway

  dsp::Reverb reverb;
  dsp::Eq eq, feedEq;      // the same for both
  dsp::FxSwitch roomFx, eqFx;
  float makeUp = -1;       // for the mics' place, smoothed; below 0 before the first block
  float crowd = 1;         // the gain for so many players at once, smoothed

  template <class Context>
  flute::Place place(Context& ctx) const {
    flute::Place p;
    p.aim = ctx.get(micAim) / 100;
    p.angle = ctx.get(micAngle);
    p.height = ctx.get(micHeight);
    p.distance = ctx.get(micDistance);
    p.spacing = ctx.get(micWidth) / 100;
    p.seat = ctx.get(seat);
    // The player isn't still: a few slow swings that never line up.
    const double much = ctx.get(sway) / 100 * 8, when = swayed + 17.3 * ctx.choice(player);   // degrees, s
    p.turn = much * (0.6 * std::sin(1.13 * when) + 0.4 * std::sin(2.71 * when + 1));
    p.tilt = 0.5 * much * (0.6 * std::sin(0.83 * when + 2) + 0.4 * std::sin(2.09 * when));
    return p;
  }
};

// Sound pressure at 1.5 m to the output.
static constexpr float kOutputPerPascal = 6;
static constexpr float kHandOver = 0.04f;   // s: how long a replaced note takes to go

void Player::prepare(const PrepareInfo& info) {
  sampleRate = static_cast<float>(info.sampleRate);
  const auto& radiation = flute::Radiation::at(info.sampleRate);
  for (auto& i : instruments) {
    i.flute.prepare(radiation);
    i.mics.prepare(info.sampleRate);
    i.gain = i.fade = 0;
  }
  playing = -1;
  held = waiting = slurred = gliding = false;
  lag = 0;
}

// The note begins in render(), where the parameters can be read.
void Player::start(const NoteOn& n, const StartInfo& s) {
  next = static_cast<int>(std::lround(s.pitch));
  fresh = true;
  elapsed = 0;
  velocity = n.vel;
  slurred = s.legato && playing >= 0 && instruments[static_cast<std::size_t>(playing)].flute.blowing();
  held = waiting = true;
}

bool Player::active() const {
  if (waiting) return true;
  for (auto& i : instruments)
    if (i.gain > 0 && i.flute.sounding()) return true;
  return false;
}

// A number for a player, much the same as a normal one, always the same for the same player.
static double trait(int player, int which) {
  flute::Random r;
  r.seed(static_cast<std::uint32_t>(player * 101 + which * 7919 + 13));
  r.uniform();
  return std::clamp(r.normal(), -1.5, 1.5);
}

void Player::render(VoiceContext& ctx, Buffer& out) {
  if (fresh) {   // who plays it, and how
    fresh = false;
    const double much = ctx.get(synth.loose) / 100;
    const int who = ctx.choice(synth.player) + static_cast<int>(chair);
    nextTuning = stronger = 0;
    lag = 0;
    faster = deeper = brighter = airier = 1;
    if (much > 0) {
      const auto chance = [this] { return std::clamp(std::sqrt(-2 * std::log(rng().uniform() + 1e-9)) * std::cos(6.2831853 * rng().uniform()), -2.0, 2.0); };
      for (int i = 0; i < ctx.choice(synth.player) * 7; ++i) rng().uniform();   // the kit gives every part of a multi the same chances
      nextTuning = much * (0.07 * trait(who, 1) + 0.04 * chance());   // semitones
      lag = static_cast<int>(std::clamp(much * (0.016 + 0.008 * trait(who, 2) + 0.008 * chance()), 0.0, 0.04) * sampleRate);
      stronger = much * (0.07 * trait(who, 3) + 0.03 * chance());
      faster = 1 + 0.1 * much * trait(who, 4);
      deeper = std::exp(0.35 * much * trait(who, 5));
      brighter = std::exp(0.5 * much * trait(who, 6));
      airier = std::exp(0.35 * much * trait(who, 7));
    }
  }

  // A late player's note starts and ends on its own sample, wherever the blocks fall.
  for (int from = 0; from < out.frames;) {
    int n = out.frames - from;
    if (waiting && elapsed < lag) n = std::min(n, lag - elapsed);
    if (!held && sinceRelease < lag) n = std::min(n, lag - sinceRelease);
    renderPart(ctx, out, from, n);
    from += n;
  }
}

void Player::renderPart(VoiceContext& ctx, Buffer& out, int from, int frames) {
  const double seconds = frames / static_cast<double>(sampleRate);
  // Velocity bends the dynamics knob's travel, so its ends stay pp and ff.
  const float touch = velocity - 0.63f;   // 80 of 127 changes nothing
  const float knob = ctx.get(synth.dynamics) / 100, bend = 9 * touch * ctx.get(synth.velLoudness) / 100;
  const double loudness = std::clamp(std::pow(std::max(knob, 0.f), std::exp2(-bend)) + stronger, 0.0, 1.0);

  // With glide the pitch is still on its way from the last note, and the
  // fingers follow it, one semitone at a time.
  const double pitch = 69 + 12 * std::log2(ctx.pitchHz() / 440);
  const bool late = waiting && elapsed < lag;   // the key is down, but this player isn't there yet
  if (waiting) elapsed += frames;
  if (late) {
    // The last note goes on as it was, whatever the keys do meanwhile.
  } else if (waiting) {
    note = next;
    tuning = nextTuning;
    target = note;
    gliding = slurred && std::abs(pitch - target) > 0.6;
    if (gliding) note = static_cast<int>(std::lround(pitch));
  } else if (gliding && std::abs(pitch - note) > 0.6) {
    note = static_cast<int>(std::lround(pitch));
    waiting = slurred = true;
    gliding = note != target;
  }
  const bool playable = note >= flute::kLowestNote && note <= flute::kHighestNote;

  const double overblown = ctx.get(synth.overblow) / 100;
  // Scales, A4, bend, vibrato: the tube a little shorter or longer than the
  // fingering's. And the player's own tuning.
  const double ratio = late ? lastRatio : playable ? ctx.pitchHz() / flute::nominalHz(note) * std::exp2(tuning / 12) * flute::inTune(note, loudness, ctx.get(synth.steady) / 100, overblown) : 1;
  lastRatio = ratio;

  const flute::Vibrato vibrato{ctx.get(synth.vibratoDepth) / 100 * deeper, ctx.get(synth.vibratoRate) * faster, ctx.get(synth.vibratoDelay)};

  const flute::Flutter fluttering{ctx.get(synth.flutter) / 100, ctx.get(synth.flutterRate), ctx.get(synth.flutterLength)};
  const double noise = ctx.get(synth.air) / 100 * airier, overtones = ctx.get(synth.overtones) / 100 * brighter;

  if (late) {
    if (playing >= 0) instruments[static_cast<std::size_t>(playing)].flute.moveTo(loudness, ratio, seconds);
  } else if (waiting && slurred && playable) {
    waiting = slurred = false;
    auto& now = instruments[static_cast<std::size_t>(playing)].flute;
    now.setOverblow(overblown);
    now.slurTo(note, loudness, ratio);
  } else if (waiting) {
    waiting = slurred = false;
    if (playing >= 0) {   // the last note gives way
      auto& last = instruments[static_cast<std::size_t>(playing)];
      last.flute.stop(kHandOver);
      last.fade = last.gain / (kHandOver * sampleRate);
    }
    playing = -1;
    if (playable) {
      int free = 0;       // an idle flute, else the quietest
      for (int i = 1; i < static_cast<int>(instruments.size()); ++i) {
        const auto level = [this](int k) { auto& x = instruments[static_cast<std::size_t>(k)]; return x.flute.sounding() ? x.gain : -1.f; };
        if (level(i) < level(free)) free = i;
      }
      playing = free;
      auto& now = instruments[static_cast<std::size_t>(free)];
      const double a = std::clamp(ctx.get(synth.attack) / 100 + 1.35f * touch * ctx.get(synth.velAttack) / 100, 0.f, 1.f);
      flute::Style style;
      style.tongue = a < 0.5 ? std::max(2 * a, 0.02) : 1 + 1.2 * (a - 0.5);   // breathed, as the research tongues, hard
      style.wander = ctx.get(synth.wander) / 100;
      style.lead = 1;
      style.overtones = overtones;
      style.noise = noise;
      style.puff = ctx.get(synth.puff) / 100;
      style.flutter = fluttering;
      style.overblow = overblown;
      style.vibrato = vibrato;
      now.flute.start(note, loudness, ratio, style, 
                      static_cast<std::uint32_t>(rng().uniform() * 2147483648.0) + static_cast<std::uint32_t>(ctx.choice(synth.player)) * 2654435761u);
      now.mics.reset();
      now.near = ctx.on(synth.micOn) ? 1.f : 0.f;
      now.gain = kOutputPerPascal;
      now.fade = 0;
    }
  } else if (playing >= 0) {
    auto& now = instruments[static_cast<std::size_t>(playing)].flute;
    now.setOverblow(overblown, seconds);
    now.moveTo(loudness, ratio, seconds);
    now.setOvertones(overtones);
    now.setUnsteadiness(ctx.get(synth.wander) / 100, noise);
    now.setVibrato(vibrato);
    now.setFlutter(fluttering);
  }
  if (!held) sinceRelease += frames;
  if (!held && !late && sinceRelease > lag && playing >= 0) instruments[static_cast<std::size_t>(playing)].flute.stop(ctx.get(synth.release));

  const flute::View view(synth.place(ctx));
  const float wanted = ctx.on(synth.micOn) ? 1.f : 0.f, step = 1 / (0.01f * sampleRate);
  std::array<float, kControlBlock> share{}, heard{}, heardRight{};
  for (auto& i : instruments) {
    if (i.gain <= 0 || !i.flute.sounding()) continue;
    float whole[kControlBlock], lips[kControlBlock], open[kControlBlock], left[kControlBlock], right[kControlBlock];
    i.flute.render(whole, lips, open, frames);
    i.mics.place(view, i.flute.holesAt());
    i.mics.process(lips, open, left, right, frames);
    for (int k = 0; k < frames; ++k) {
      i.near += std::clamp(wanted - i.near, -step, step);
      const float all = whole[k] * i.gain;
      const float l = all + (left[k] * i.gain - all) * i.near;
      out.left[from + k] += l;
      const float r = all + (right[k] * i.gain - all) * i.near;
      heard[static_cast<std::size_t>(k)] += l;
      heardRight[static_cast<std::size_t>(k)] += r;
      out.right[from + k] += r;
      share[static_cast<std::size_t>(k)] += all;
      if (i.fade > 0) i.gain = std::max(0.f, i.gain - i.fade);
    }
  }
  for (std::size_t k = 0; k < static_cast<std::size_t>(frames); ++k) {
    synth.feed[static_cast<std::size_t>(from) + k] += share[k];
    synth.wrote[static_cast<std::size_t>(from) + k] += heard[k];
    synth.wroteRight[static_cast<std::size_t>(from) + k] += heardRight[k];
  }
  auto& mine = synth.feeds[chair];
  mine.last = share[static_cast<std::size_t>(frames - 1)];
  mine.fed = true;
}

void ConcertFlute::prepare(const PrepareInfo& info) {
  reverb.prepare(info.sampleRate);
  eq.prepare(info.sampleRate);
  feedEq.prepare(info.sampleRate);
  roomFx.prepare(info.sampleRate);
  eqFx.prepare(info.sampleRate);
  for (auto& f : feeds) f = {};
  feed.fill(0);
  wrote.fill(0);
  wroteRight.fill(0);
  makeUp = -1;
  crowd = kitLevel = 1;
  swayed = 0;
}

static constexpr float kWet = 0.4f;          // at 100 % the room is about as loud as the flute; the amount is squared
// The room's loudness against the flute's own, at 100 %, as power (measured on a line in each space).
static constexpr float kRoomPower[] = {3.7f, 2.1f, 2.6f, 1.9f, 1.8f};

void ConcertFlute::processGlobal(GlobalContext& ctx, Buffer& io) {
  const int n = std::min(io.frames, kControlBlock);
  const float rate = static_cast<float>(ctx.sampleRate());
  swayed += n / static_cast<double>(rate);

  // A voice the kit has taken away leaves nothing behind but the end of its last sample.
  const float dying = std::exp(-1 / (0.003f * rate));
  for (auto& f : feeds) {
    if (!f.fed && f.last != 0) {
      for (int i = 0; i < n; ++i) feed[static_cast<std::size_t>(i)] += f.last *= dying;
      if (std::abs(f.last) < 1e-7f) f.last = 0;
    }
    f.fed = false;
  }

  float both = 0, own = 0, bothRight = 0, ownRight = 0;
  for (std::size_t i = 0; i < static_cast<std::size_t>(n); ++i) {
    both += wrote[i] * io.left[i];
    own += wrote[i] * wrote[i];
    bothRight += wroteRight[i] * io.right[i];
    ownRight += wroteRight[i] * wroteRight[i];
    wrote[i] = wroteRight[i] = 0;
  }
  const float before = kitLevel;
  // A voice panned aside is turned down on the other side only: the louder one tells.
  if (own + ownRight > 2e-12f) kitLevel = std::clamp(std::max(both / std::max(own, 1e-12f), bothRight / std::max(ownRight, 1e-12f)), 0.f, 1.f);

  // Several players add up. Each gives way a little (2 dB for every doubling), so that chords don't hit the limiter.
  const float goal = std::pow(10.f, -2 * std::log2(static_cast<float>(std::max(ctx.activeVoices(), 1))) / 20);
  const float follow = 1 - std::exp(-1 / (0.05f * rate));
  float room[kControlBlock], spare[kControlBlock];
  for (int i = 0; i < n; ++i) {
    crowd += (goal - crowd) * follow;
    io.left[i] *= crowd;
    io.right[i] *= crowd;
    room[i] = feed[static_cast<std::size_t>(i)] * crowd * (before + (kitLevel - before) * static_cast<float>(i + 1) / static_cast<float>(n));
    feed[static_cast<std::size_t>(i)] = 0;
  }

  eqFx.set(ctx.on(eqOn) && !ctx.fxBypassed());
  if (eqFx.stopped()) {
    eq.reset();
    feedEq.reset();
  }
  if (eqFx.active()) {
    dsp::Eq::Settings st;
    st.lowCutHz = ctx.get(eqHp);
    st.lowCutSlope = ctx.choice(eqHpSlope);
    st.highCutHz = ctx.get(eqLp);
    st.highCutSlope = ctx.choice(eqLpSlope);
    for (std::size_t k = 0; k < dsp::kEqBands; ++k) st.band[k] = {ctx.get(eqFreq[k]), ctx.get(eqGain[k]), ctx.get(eqQ[k])};
    float dryL[kControlBlock], dryR[kControlBlock], dryRoom[kControlBlock];
    std::copy(io.left, io.left + n, dryL);
    std::copy(io.right, io.right + n, dryR);
    std::copy(room, room + n, dryRoom);
    std::copy(room, room + n, spare);
    eq.process(st, io.left, io.right, n);
    feedEq.process(st, room, spare, n);
    for (int i = 0; i < n; ++i) {
      const float g = eqFx.next();
      io.left[i] = dryL[i] + (io.left[i] - dryL[i]) * g;
      io.right[i] = dryR[i] + (io.right[i] - dryR[i]) * g;
      room[i] = dryRoom[i] + (room[i] - dryRoom[i]) * g;
    }
  }

  // In a multi with a room of its own, that one hears the flute.
  const bool shared = ctx.bus().shared, wanted = ctx.on(roomOn) && !ctx.fxBypassed();
  if (shared) {
    Buffer send = ctx.send();
    for (int i = 0; i < n; ++i) send.add(i, room[i] * std::max(makeUp, 0.f));
  }
  roomFx.set(wanted);
  float inL[kControlBlock], inR[kControlBlock], wetL[kControlBlock], wetR[kControlBlock], gain[kControlBlock];
  const Ramp mix = ctx.ramp(amount);
  // With nobody playing the room rings out and then rests, costing nothing.
  const bool anyone = ctx.activeVoices() > 0 || eqFx.active();
  bool on = false;
  for (int i = 0; i < n; ++i) {
    const float m = std::max(mix.at(i), 0.f) * 0.01f;
    gain[i] = kWet * m * m * roomFx.next();
    on = on || (gain[i] > 0 && !shared && anyone);
    inL[i] = inR[i] = on ? room[i] : 0;
  }

  // A hand on the fader: wherever the mics are, the whole is about as loud.
  float up = 1;
  if (ctx.on(micOn)) {
    const float direct = static_cast<float>(flute::View(place(ctx)).power), amp = (shared ? ctx.bus().wetGain : gain[n - 1]) / kWet;
    const float behind = kRoomPower[static_cast<std::size_t>(ctx.choice(space))] * amp * amp;
    up = std::min(std::sqrt((1 + behind) / (direct + behind)), 4.f);   // at most 12 dB: the peaks of a far room would clip
  }
  const dsp::Reverb::Settings st{ctx.choice(space), ctx.get(decay), 1, ctx.get(damping), ctx.get(predelay), 0, 60, 12000, on};
  const bool ringing = reverb.process(st, inL, inR, wetL, wetR, n);
  if (makeUp < 0 || (ctx.activeVoices() == 0 && !ringing)) makeUp = up;   // the first of all: no fading in from another place's level
  for (int i = 0; i < n; ++i) {
    makeUp += (up - makeUp) * follow;
    io.left[i] = makeUp * (io.left[i] + (ringing ? gain[i] * wetL[i] : 0));
    io.right[i] = makeUp * (io.right[i] + (ringing ? gain[i] * wetR[i] : 0));
  }
}

SK_SYNTH(ConcertFlute)
