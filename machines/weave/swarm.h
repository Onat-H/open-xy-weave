#pragma once
// Plaits' SwarmEngine (plaits/dsp/engine/swarm_engine.cc) with its
// GrainEnvelope, AdditiveSawOscillator and SwarmVoice
// (plaits/dsp/engine/swarm_engine.h) and FastSineOscillator
// (plaits/dsp/oscillator/sine_oscillator.h), in fixed point.
#include "engines.h"
#include "noise_math.h"

namespace weave {
namespace noise {
// Plaits' GrainEnvelope with TRIG patched (its burst mode): a grain phase
// that a note restarts at its middle, sixteen times as fast as the density,
// each grain slowing by a random 0.8..1; at every grain a new random target
// for the voice's pitch. Below a size ratio of 1 the pitch glides from one
// target to the next; above it, it jumps and a raised cosine shapes the grain.
// The phase is kept to 2^-31 and the rate to 32 significant bits, so a grain
// ends at the render Plaits' float ends it at and the random words stay in
// step (Plaits draws two a grain).
class GrainEnvelope {
 public:
    void init() {
        from_ = 0;
        interval_ = kOne31;
        phase_ = 1u << 31;  // 1.0
        fm_ = 0;
        amplitude_ = kOne30;  // 0.5
        previous_large_ = false;
        filter_coefficient_ = 0;
        increment_ = 0;
        held_m_ = 0;  // a Float's mantissa is never 0
        held_e_ = 0;
        held_fm_ = 0;
    }

    // rate is the density, fm Q27 (16 = 2^31).
    void step(const Float& rate, bool start_burst, Random& random) {
        bool randomize = false;
        if (start_burst) {
            phase_ = 1u << 30;  // 0.5
            fm_ = 1u << 31;       // 16
            randomize = true;
        } else {
            // rate fm, below 1.3: it changes only with a grain or the density.
            if (rate.m != held_m_ || rate.e != held_e_ || fm_ != held_fm_) {
                increment_ = fixed_of(times(rate, make(fm_, -27)), 31);
                held_m_ = rate.m;
                held_e_ = rate.e;
                held_fm_ = fm_;
            }
            const u64 phase = static_cast<u64>(phase_) + increment_;
            phase_ = static_cast<u32>(phase) & 0x7fffffffu;  // phase -= int(phase)
            randomize = phase >= (1u << 31);
        }
        if (randomize) {
            from_ += interval_;  // the previous target
            interval_ = static_cast<i32>(float_word(random.word()) >> 1) - from_;
            // fm *= 0.8 + 0.2 GetFloat(), Q32.
            const u32 factor = 3435973837u + static_cast<u32>(wide(float_word(random.word()), 858993459u) >> 32);
            fm_ = static_cast<u32>(wide(fm_, factor) >> 32);
        }
    }

    // The pitch's position from -1 to 1 (gliding) or 0 to 1 (grains), Q31.
    i32 frequency(bool large) const {
        if (large) return from_;
        const i32 x = maximum(from_ + mul(interval_, static_cast<i32>(phase_)), 0);
        return (x - kOne30) * 2;
    }

    // size_ratio Q25: the grain's raised cosine above 1, followed by a one-pole
    // whose coefficient restarts at 0.5 - 0.475 when the size ratio crosses 1. Q31.
    i32 amplitude(i32 size_ratio) {
        const bool large = size_ratio >= (1 << 25);
        i32 target = kOne31;
        if (large) {
            // phase - 0.5, Q32 signed, times the ratio: 2 p in Q25, within ±2.
            const i32 p2 = clamp(mul(static_cast<i32>(phase_ * 2 - 0x80000000u), size_ratio), -(1 << 26), 1 << 26);
            const i32 e = sine(0x40000000u + static_cast<u32>(p2) * 32u);  // Sine(0.5 p + 1.25), Q30
            target = e >= kOne30 ? kOne31 : e + kOne30;                      // (e + 1) / 2
        }
        if (large != previous_large_) filter_coefficient_ = kOne30;
        filter_coefficient_ = mul(filter_coefficient_, 2040109466);  // 0.95
        previous_large_ = large;
        amplitude_ += mul(kOne30 - filter_coefficient_, target - amplitude_);
        return amplitude_;
    }

 private:
    i32 from_, interval_;  // Q31
    u32 phase_;            // Q31, below 1.0 once stepped
    u32 fm_;               // Q27
    i32 amplitude_;        // Q31
    bool previous_large_;
    i32 filter_coefficient_;  // Q31
    u32 increment_;           // rate fm, Q31, for the rate and fm held
    u32 held_m_;
    i32 held_e_;
    u32 held_fm_;
};

// Plaits' AdditiveSawOscillator: a polyBLEP saw added to out at a level,
// both interpolated over the chunk. Frequency Q32 (at most 0.25), level
// Q31, out Q29.
class AdditiveSaw {
 public:
    void init() {
        phase_ = 0;
        next_sample_ = 0;
        frequency_ = 42949673;  // 0.01
        frequency_of_chunk_ = frequency_;
        gain_ = 0;
    }

    void render(u32 frequency, i32 level, i32* out) {
        if (frequency > kMaxFrequency) frequency = kMaxFrequency;
        if (frequency == frequency_) {
            run(Held(static_cast<i32>(frequency)), Ramp(gain_, level), out);
        } else {
            run(Ramp(static_cast<i32>(frequency_), static_cast<i32>(frequency)), Ramp(gain_, level), out);
        }
        frequency_ = frequency_of_chunk_;
    }

 private:
    template <class F>
    void run(F fm, Ramp gain, i32* out) {
        u32 phase = phase_;
        i32 next_sample = next_sample_;  // Q31
        for (unsigned i = 0; i < kChunk; ++i) {
            i32 this_sample = next_sample;
            next_sample = 0;
            const u32 f = static_cast<u32>(fm.next());
            const u32 previous = phase;
            phase += f;
            if (phase < previous) {
                const i32 t = fraction(phase, f);
                this_sample -= this_blep(t);
                next_sample -= next_blep(t);
            }
            next_sample += static_cast<i32>(phase >> 1);
            out[i] += mul(this_sample - kOne30, gain.next()) >> 1;  // (2 x - 1) gain
        }
        phase_ = phase;
        next_sample_ = next_sample;
        frequency_of_chunk_ = static_cast<u32>(fm.value);
        gain_ = gain.value;
    }

    u32 phase_;
    i32 next_sample_;
    u32 frequency_;
    u32 frequency_of_chunk_;
    i32 gain_;
};

// A FastSine's chunk: its state and the ramps of its epsilon and amplitude.
struct SineChunk {
    i32 x, y;     // Q29
    i32 e, de;    // epsilon, Q30
    i32 a, da;    // amplitude, Q31
};

// Plaits' FastSineOscillator in its additive mode: a magic circle, its
// epsilon 2 sin(pi f) approximated as Fast2Sin, renormalised by Carmack's
// inverse square root when its radius drifts past 0.5 or 2. Frequency Q32,
// amplitude Q31, out Q29. The swarm steps its eight circles side by side
// (SineChunk), between begin() and end().
class FastSine {
 public:
    void init() {
        x_ = kOne29;  // 1, Q29
        y_ = 0;
        epsilon_ = 0;
        amplitude_ = 0;
    }

    void begin(u32 frequency, i32 amplitude, SineChunk& c) const {
        if (frequency >= kMaxFrequency) {
            frequency = kMaxFrequency;
            amplitude = 0;
        } else {
            amplitude = mul(amplitude, kOne31 - static_cast<i32>(frequency) * 2);  // 1 - 4 f
        }
        // Fast2Sin: pi f (2 - 0.32 (pi f)^2), Q30.
        const i32 pf = mul(static_cast<i32>(frequency), 1686629713);  // Q30
        const i32 epsilon = mul(pf, kOne31 - mul(mul(pf, pf), 1374389535)) * 2;  // 2 pi f (1 - 0.16 (pi f)^2)
        // stmlib's ParameterInterpolator, as Ramp.
        c.e = epsilon_;
        c.de = (epsilon - epsilon_) / static_cast<i32>(kChunk);
        c.a = amplitude_;
        c.da = (amplitude - amplitude_) / static_cast<i32>(kChunk);
        c.x = x_;
        c.y = y_;
        normalize(c.x, c.y);
    }
    // One sample of the circle, its output added to the sum.
    static i32 step(SineChunk& c) {
        c.e += c.de;
        c.x += mul(c.e, c.y) * 2;
        c.y -= mul(c.e, c.x) * 2;
        c.a += c.da;
        return mul(c.a, c.x);
    }
    void end(const SineChunk& c) {
        x_ = c.x;
        y_ = c.y;
        epsilon_ = c.e;
        amplitude_ = c.a;
    }

 private:
    // stmlib's fast_rsqrt_carmack of the float x^2 + y^2 when the radius
    // leaves 0.5..2: its bit trick on the float's fields (the port's sum
    // truncated to 24 bits where the float's is rounded), then its Newton step.
    static void normalize(i32& x, i32& y) {
        const u32 norm = static_cast<u32>(mul(x, x)) + static_cast<u32>(mul(y, y));  // Q27
        if ((norm > (1u << 26) && norm < (1u << 28)) || norm < (1u << 20)) return;  // the circle never stops
        const i32 top = 31 - clz32(norm);                                    // norm in 2^(top - 27) [1, 2)
        const u32 mantissa = norm << (31 - top);                                     // Q31 of 1..2
        const u32 bits = (static_cast<u32>(top - 27 + 127) << 23) | ((mantissa >> 8) & 0x7fffffu);
        const u32 i = 0x5f3759dfu - (bits >> 1);
        const i32 e = static_cast<i32>((i >> 23) & 0xffu) - 127;            // y0 = 2^e ym, within 2^-3..2^3
        const i32 ym = static_cast<i32>(((i & 0x7fffffu) | 0x800000u) << 6);  // Q29 of 1..2
        // norm y0^2 = mantissa ym^2 2^(top - 27 + 2 e), near 1.
        const i32 p = mul(mul(ym, ym), static_cast<i32>(mantissa >> 1));     // Q27 * Q30: Q26
        const i32 s = top - 27 + 2 * e;
        const i32 product = s >= 0 ? p << s : p >> -s;                       // Q26
        const i32 factor = 3 * (1 << 25) - (product >> 1);                  // 1.5 - norm y0^2 / 2, Q26
        const i32 scale = mul(ym, factor << 4);                              // y1 / 2^e, Q28
        x = mul(x, scale) * (1 << (e + 3));
        y = mul(y, scale) * (1 << (e + 3));
    }

    i32 x_, y_;  // Q29
    i32 epsilon_, amplitude_;
};

// Plaits' SwarmVoice: a grain envelope, a saw and a sine on one pitch.
class SwarmVoice {
 public:
    void init(int index) {
        // rank = (i - 3) / 3: Plaits' (kNumSwarmVoices - 1) / 2 is an integer division.
        rank_octaves_ = (index - 3) * 22369621;  // 4 rank octaves at full spread, Q24
        // rank (rank + 0.01) / 4, Q31.
        static const i32 kLinear[8] = {531502208, 235030176, 57862760, 0, 61441896, 242188448, 542239616, 961595520};
        linear_ = kLinear[index];
        envelope_.init();
        saw.init();
        sine.init();
        held_f0_ = 0;
        held_octaves_ = held_spread_ = 0;
        held_frequency_ = 0;
    }

    // The chunk's grain step: the voice's frequency (Q32) and level (Q31).
    void control(u32 f0, const Float& density, bool start_burst, i32 spread, i32 size_ratio, Random& random,
                 u32& frequency, i32& amplitude) {
        envelope_.step(density, start_burst, random);
        amplitude = envelope_.amplitude(size_ratio) >> 3;  // / kNumSwarmVoices
        const i32 expo = envelope_.frequency(size_ratio >= (1 << 25));
        // f0 2^(48 expo spread rank / 12) (1 + rank (rank + 0.01) spread / 4);
        // a grain's pitch holds until the next grain or a change of f0 or spread.
        const i32 octaves = mul(expo, mul(spread, rank_octaves_));
        if (f0 != held_f0_ || octaves != held_octaves_ || spread != held_spread_) {
            const u32 f = transpose(f0, octaves, 0x7fffffffu);
            const u32 linear = static_cast<u32>(mul(static_cast<i32>(f), mul(spread, linear_)));
            held_frequency_ = f + linear > 0x7fffffffu ? 0x7fffffffu : f + linear;
            held_f0_ = f0;
            held_octaves_ = octaves;
            held_spread_ = spread;
        }
        frequency = held_frequency_;
    }

    AdditiveSaw saw;
    FastSine sine;

 private:
    i32 rank_octaves_, linear_;
    GrainEnvelope envelope_;
    u32 held_f0_;  // no f0 is 0: note_range
    i32 held_octaves_, held_spread_;
    u32 held_frequency_;
};
}  // namespace noise

// Plaits' SwarmEngine, "granular cloud": eight voices, each a saw (OUT) and
// a sine (AUX) on a pitch that the voice's grains move about the note.
// HARMONICS spreads the voices' pitches, up to four octaves about the note
// (spread^3), and detunes them apart; TIMBRE sets the grains' density; MORPH
// their size: from glissandi between random pitches (above about 75) to ever
// shorter grains (toward 0). TRIG is patched, so each note starts a burst
// whose grains slow down as it goes.
class SwarmEngine {
 public:
    static const bool kPorted = true;

    void init() {
        random_.init();
        shift_ = 0;
        held_.init();
        for (int i = 0; i < kVoices; ++i) voice_[i].init(i);
    }

    void prepare(const Controls& c, u32) {
        using noise::Float;
        start_burst_ = (c.trigger & kTriggerRisingEdge) != 0;
        shift_ = c.rate_shift;
        if (held_.same(c, 0)) return;
        // density = NoteToFrequency(120 timbre) 0.025 16: A4 2^(10 timbre - 5.75), times 0.4.
        density_ = noise::times(noise::make(2194036808u, -39), noise::exp2(mul(c.timbre, 10 << 24) - 96468992));
        spread_ = mul(mul(c.harmonics, c.harmonics), c.harmonics);
        // size_ratio = 0.25 2^(7 (1 - morph)), Q25.
        size_ratio_ = static_cast<i32>(noise::fixed_of(noise::exp2(mul(kOne31 - c.morph, 7 << 24)), 23));
    }

    // The voices' grains step in Plaits' order, which draws the random words;
    // their saws, then their sines side by side, follow. At half the rate a
    // chunk lasts twice as long: the grains step twice, the saws take the second.
    void render(unsigned chunk, u32 f0, i32* out, i32* aux, bool want_out, bool want_aux) {
        f0 = noise::note_range(f0);
        u32 frequency[kVoices];
        i32 amplitude[kVoices];
        for (u32 step = 0; step <= shift_; ++step) {
            i32 size_ratio = size_ratio_;
            for (int v = 0; v < kVoices; ++v) {
                voice_[v].control(f0, density_, start_burst_ && chunk == 0 && step == 0, spread_, size_ratio, random_, frequency[v], amplitude[v]);
                size_ratio = mul(size_ratio, 2083059139);  // 0.97
            }
        }
        for (unsigned i = 0; i < kChunk; ++i) out[i] = aux[i] = 0;
        if (want_out)
            for (int v = 0; v < kVoices; ++v) voice_[v].saw.render(frequency[v], amplitude[v], out);
        if (want_aux) {
            noise::SineChunk sine[kVoices];
            for (int v = 0; v < kVoices; ++v) voice_[v].sine.begin(frequency[v], amplitude[v], sine[v]);
            for (unsigned i = 0; i < kChunk; ++i) {
                i32 sum = 0;
                for (int v = 0; v < kVoices; ++v) sum += noise::FastSine::step(sine[v]);
                aux[i] = sum;
            }
            for (int v = 0; v < kVoices; ++v) voice_[v].sine.end(sine[v]);
        }
    }

 private:
    static const int kVoices = 8;

    Random random_;
    noise::SwarmVoice voice_[kVoices];
    // Per block.
    noise::Float density_;
    i32 spread_;
    i32 size_ratio_;
    bool start_burst_;
    u32 shift_;  // Controls' rate_shift
    HeldControls held_;
};
}  // namespace weave
