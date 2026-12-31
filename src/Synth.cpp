// Concert Flute: the synthkit side. The flute itself is in src/model/.
#include <synthkit/synth.h>

#include <algorithm>
#include <array>
#include <cmath>

#include "model/Flute.h"

using namespace sk;

struct ConcertFlute;

// One player. There is no kit envelope: the breath and the jet shape the note.
//
// A tongued note starts on a flute of its own while the last one rings out, so
// nothing clicks. A slurred one goes on with the same flute: the fingers move
// and the breath doesn't stop.
struct Player : Voice {
  explicit Player(ConcertFlute& s) : synth(s) {}

  void prepare(const PrepareInfo& info) override;
  void start(const NoteOn& n, const StartInfo& s) override;
  void release() override { held = false; }
  void render(VoiceContext& ctx, Buffer& out) override;
  bool active() const override;

  ConcertFlute& synth;

  struct Instrument {
    flute::Flute flute;
    float gain = 0, fade = 0;   // fade: how much the gain drops per sample, once replaced
  };
  std::array<Instrument, 3> instruments;
  int playing = -1;             // which one has the note
  bool held = false, waiting = false, slurred = false;
  int target = 72;              // the key's note
  int note = 72;                // the fingering: the nearest semitone to the key's pitch
  bool gliding = false;         // the fingers run through the notes on the way
  float velocity = 0;
  float sampleRate = 48000;
};

struct ConcertFlute : Synth {
  Param dynamics, velLoudness, attack, velAttack, release, steady, wander;
  Param vibratoDepth, vibratoRate, vibratoDelay;
  Param air, puff, flutter, flutterRate, flutterLength, overblow;

  void defineParams(ParamBuilder& b) override {
    dynamics = b.add("dynamics").name("Dynamics").range(0, 100).def(50).unit("%").smoothing(30).modulatable().group("Playing")
                .cc(1).cc(2).cc(11);   // mod wheel, breath, expression
    velLoudness = b.add("dynamics.vel").name("Velocity to Loudness").range(0, 100).def(50).unit("%").group("Playing");
    attack = b.add("attack").name("Attack").range(0, 100).def(50).unit("%").group("Playing");
    velAttack = b.add("attack.vel").name("Velocity to Attack").range(0, 100).def(50).unit("%").group("Playing");
    release = b.add("release").name("Release").range(0.05, 0.8).log().def(0.12).unit("s").group("Playing");
    steady = b.add("steady").name("Pitch Correction").range(0, 100).def(50).unit("%").group("Player");
    wander = b.add("wander").name("Wander").range(0, 200).def(100).unit("%").modulatable().group("Player");
    vibratoDepth = b.add("vibrato.depth").name("Vibrato").range(0, 150).def(60).unit("%").modulatable().group("Vibrato");
    vibratoRate = b.add("vibrato.rate").name("Vibrato Rate").range(3, 8).def(4.8).unit("Hz").modulatable().group("Vibrato");
    vibratoDelay = b.add("vibrato.delay").name("Vibrato Delay").range(0, 2).def(0.35).unit("s").group("Vibrato");
    air = b.add("air").name("Air").range(0, 400).exp(2).def(100).unit("%").modulatable().group("Air");
    puff = b.add("puff").name("Puff").range(0, 100).def(0).unit("%").modulatable().group("Air");
    flutter = b.add("flutter").name("Flutter").range(0, 100).def(0).unit("%").modulatable().group("Techniques");
    flutterRate = b.add("flutter.rate").name("Flutter Rate").range(15, 35).def(25).unit("Hz").modulatable().group("Techniques");
    flutterLength = b.add("flutter.length").name("Flutter Length").range(0.05, flute::kFlutterOn).log().def(0.35).unit("s").group("Techniques");
    overblow = b.add("overblow").name("Overblow").range(0, 100).def(0).unit("%").smoothing(20).modulatable().group("Techniques");
  }

  std::unique_ptr<Voice> makeVoice() override { return std::make_unique<Player>(*this); }
};

// Sound pressure at 1.5 m to the output: the loudest notes peak near -6 dBFS.
static constexpr float kOutputPerPascal = 6;
static constexpr float kHandOver = 0.04f;   // s: how long a replaced note takes to go

void Player::prepare(const PrepareInfo& info) {
  sampleRate = static_cast<float>(info.sampleRate);
  const auto& radiation = flute::Radiation::at(info.sampleRate);
  for (auto& i : instruments) {
    i.flute.prepare(radiation);
    i.gain = i.fade = 0;
  }
  playing = -1;
  held = waiting = slurred = gliding = false;
}

// The note begins in render(), where the parameters can be read.
void Player::start(const NoteOn& n, const StartInfo& s) {
  note = static_cast<int>(std::lround(s.pitch));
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

void Player::render(VoiceContext& ctx, Buffer& out) {
  // Velocity bends the dynamics knob's travel, so its ends stay pp and ff.
  const float touch = velocity - 0.63f;   // 80 of 127 changes nothing
  const float knob = ctx.get(synth.dynamics) / 100, bend = 9 * touch * ctx.get(synth.velLoudness) / 100;
  const double loudness = std::pow(std::max(knob, 0.f), std::exp2(-bend));

  // With glide the pitch is still on its way from the last note, and the
  // fingers follow it, one semitone at a time.
  const double pitch = 69 + 12 * std::log2(ctx.pitchHz() / 440);
  if (waiting) {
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
  const double ratio = playable ? ctx.pitchHz() / flute::nominalHz(note) * flute::inTune(note, loudness, ctx.get(synth.steady) / 100, overblown) : 1;

  const flute::Vibrato vibrato{ctx.get(synth.vibratoDepth) / 100, ctx.get(synth.vibratoRate), ctx.get(synth.vibratoDelay)};

  const flute::Flutter fluttering{ctx.get(synth.flutter) / 100, ctx.get(synth.flutterRate), ctx.get(synth.flutterLength)};
  const double noise = ctx.get(synth.air) / 100;

  if (waiting && slurred && playable) {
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
      style.noise = noise;
      style.puff = ctx.get(synth.puff) / 100;
      style.flutter = fluttering;
      style.overblow = overblown;
      style.vibrato = vibrato;
      now.flute.start(note, loudness, ratio, style, static_cast<std::uint32_t>(rng().uniform() * 2147483648.0));
      now.gain = kOutputPerPascal;
      now.fade = 0;
    }
  } else if (playing >= 0) {
    auto& now = instruments[static_cast<std::size_t>(playing)].flute;
    now.setOverblow(overblown);
    now.moveTo(loudness, ratio, static_cast<double>(out.frames) / sampleRate);
    now.setUnsteadiness(ctx.get(synth.wander) / 100, noise);
    now.setVibrato(vibrato);
    now.setFlutter(fluttering);
  }
  if (!held && playing >= 0) instruments[static_cast<std::size_t>(playing)].flute.stop(ctx.get(synth.release));

  for (auto& i : instruments) {
    if (i.gain <= 0 || !i.flute.sounding()) continue;
    float sound[kControlBlock];
    i.flute.render(sound, out.frames);
    for (int k = 0; k < out.frames; ++k) {
      out.add(k, sound[k] * i.gain);
      if (i.fade > 0) i.gain = std::max(0.f, i.gain - i.fade);
    }
  }
}

SK_SYNTH(ConcertFlute)
