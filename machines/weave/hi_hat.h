#pragma once
// Plaits' HiHatEngine (plaits/dsp/engine/hi_hat_engine.cc) with its HiHat,
// SquareNoise and RingModNoise (plaits/dsp/drums/hi_hat.h), in fixed point.
#include "drums_dsp.h"

namespace weave {
namespace drums {
// The hats' square oscillators and clocked noise are not band-limited: each
// edge lands on a whole sample, and one edge a sample early or late is a
// full step through OUT's resonant band-pass, 30 dB below the hat (upstream
// a millionth sharper differs from itself by 15 to 30 dB). Where the edges
// fall rests on Plaits' float rounding of a few quantities: the square
// oscillators' increments (2 f0 ratio, truncated to integers), the noise
// clock's rate and its phase. The port rounds just these as a float does,
// so its edges land where Plaits' do; the rest is fixed point as elsewhere.
// to_float: x rounded to 24 significant bits, ties to even.
inline u64 to_float(u64 x) {
    if (x < (static_cast<u64>(1) << 24)) return x;
    const int drop = 40 - clz64(x);
    const u64 unit = static_cast<u64>(1) << drop, half = unit >> 1, rest = x & (unit - 1);
    x -= rest;
    return rest > half || (rest == half && (x & unit)) ? x + unit : x;
}

// The noise clock's rate, f0 (16 + 16 (1 - h^2)) up to 0.5, as float
// computes it from HARMONICS (Q31) and f0 (Q32); Q32. Once a chunk.
inline u32 noise_rate(u32 f0, i32 harmonics) {
    const u64 one = static_cast<u64>(1) << 62;
    const u64 h = to_float(static_cast<u32>(harmonics));  // Q31
    const u64 m = to_float(one + to_float(one - to_float(wide(static_cast<u32>(h), static_cast<u32>(h)))));  // (16 + 16 (1 - h^2)) / 16, Q62
    // m = M 2^e with M within 24 bits: f0 16 m / 2^62 in Q32 is f0 M / 2^(58 - e).
    const int e = 40 - clz64(m);
    const u64 rate = to_float(wide(f0, static_cast<u32>(m >> e))) >> (58 - e);
    return rate >= kHalfCycle ? kHalfCycle : static_cast<u32>(rate);
}

// One step of Plaits' float noise clock: phase += rate, less 1.0 once past
// it; true on that step. Below 1.0 the sum keeps 24 bits; past it, 23 after
// the point (a multiple of 2^-23).
inline bool clock_step(u32& phase, u32 rate) {
    u32 s = phase + rate;
    bool wrapped = s < phase;
    const int width = wrapped ? 33 : 32 - clz32(s | 1);
    if (width > 24) {
        const u32 unit = 1u << (width - 24), half = unit >> 1, rest = s & (unit - 1);
        s -= rest;
        if (rest > half || (rest == half && (s & unit))) {
            s += unit;
            if (!s) wrapped = true;  // rounded up to 1.0
        }
    }
    phase = s;
    return wrapped;
}

// Plaits' SquareNoise, the 808's metallic noise: six square oscillators at
// inharmonic ratios of 2 f0 (nominally 414 Hz), summed without band-limiting
// (0.33 per high one, minus 1). Q27.
class SquareNoise {
 public:
    void init() {
        for (int i = 0; i < 6; ++i) phase_[i] = 0;
    }

    // When f0 changes.
    void set(u32 f0) {
        // 1, 1.304, 1.466, 1.787, 1.932, 2.536 (as floats), Q29.
        static const u32 kRatios[6] = {536870912u, 700079680u, 787052736u, 959388288u, 1037234624u, 1361504640u};
        for (int i = 0; i < 6; ++i) {
            const u64 f = to_float(wide(f0, kRatios[i])) >> 28;  // 2 f0 ratio as a float, Q32
            increment_[i] = f >= kHighest ? kHighest : static_cast<u32>(f);
        }
    }

    void render(i32* out) {
        for (unsigned i = 0; i < kChunk; ++i) {
            i32 high = 0;
            for (int k = 0; k < 6; ++k) {
                phase_[k] += increment_[k];
                high += static_cast<i32>(phase_[k] >> 31);
            }
            out[i] = high * 44291850 - (1 << 27);  // 0.33 high - 1
        }
    }

 private:
    static const u32 kHighest = 2143188736u;  // 0.499
    u32 phase_[6];
    u32 increment_[6];
};

// Plaits' RingModNoise, a more metallic noise: three pairs of a square and a
// saw (band-limited), each pair ring-modulated, summed. Q27.
class RingModNoise {
 public:
    void init() {
        for (int i = 0; i < 6; ++i) oscillator_[i].init();
    }

    // When f0 changes: ratio = 2 f0 / (0.01 + 2 f0), one division.
    void set(u32 f0) {
        const u32 f = f0 << 1;
        const u64 ratio = static_cast<u64>(unit_of(over(f, reciprocal(f + 42949673u))));  // Q31
        static const u32 kFrequencies[6] = {19478310u, 733358336u, 49669688u, 786436736u, 71095832u, 1022611264u};  // 200, 7530, 510, 8075, 730, 10500 Hz
        for (int i = 0; i < 6; ++i) frequency_[i] = static_cast<u32>(wide(kFrequencies[i], static_cast<u32>(ratio)) >> 31);
    }

    void render(i32* out) {
        i32 square[kChunk], saw[kChunk];
        for (unsigned i = 0; i < kChunk; ++i) out[i] = 0;
        for (int pair = 0; pair < 3; ++pair) {
            oscillator_[2 * pair].render<true>(frequency_[2 * pair], square);
            oscillator_[2 * pair + 1].render<false>(frequency_[2 * pair + 1], saw);
            for (unsigned i = 0; i < kChunk; ++i) out[i] += mul(square[i], saw[i]);  // Q29 x Q29: Q27
        }
    }

 private:
    Oscillator oscillator_[6];
    u32 frequency_[6];
};

// Plaits' HiHat: metallic noise through a band-pass at TIMBRE's cutoff,
// clocked noise mixed in by HARMONICS, a VCA on a decaying envelope (MORPH),
// then a high-pass at the same cutoff. OUT's hat: the 808's square noise, a
// resonant band-pass and its swing VCA; AUX's: ring-modulated noise, a gentle
// band-pass, a linear VCA and a two-stage envelope. Q27, out in Q29.
template <class MetallicNoise, bool kSwing, bool kResonance, bool kTwoStage>
class HiHat {
 public:
    void init() {
        envelope_ = 0;
        noise_sample_ = 0;
        metallic_noise_.init();
        noise_coloration_.init();
        hpf_.init();
        cutoff_ = 0xffffffffu;  // none yet
    }

    // Per block: TIMBRE (tone), MORPH (decay), the accent.
    void prepare(i32 tone, i32 decay, i32 accent) {
        // 1 - 0.003 2^(-84 decay / 12), 1 - 0.0025 2^(-36 decay / 12).
        envelope_decay_ = float_decay(static_cast<i32>(times(6442451u, transposition(-mul(decay, 84 << 16)), 0x7fffffffu)));
        cut_decay_ = float_decay(static_cast<i32>(times(5368709u, transposition(-mul(decay, 36 << 16)), 0x7fffffffu)));
        // (1.5 + 0.5 (1 - decay)) (0.3 + 0.7 accent), Q30.
        level_ = mul(kOne30 - (decay >> 3), 644245094 + mul(accent, 1503238554)) * 2;
        // 150 Hz 2^(72 tone / 12), up to 16 kHz.
        const u32 cutoff = times(14608732u, transposition(mul(tone, 72 << 16)), 1558264832u);
        if (cutoff != cutoff_) {
            cutoff_ = cutoff;
            const i32 g = tan_accurate(cutoff);
            // Resonance 3 + 3 tone or 1: r = 1 / it, Q30.
            const i32 r = kResonance ? inverse_q31((static_cast<u64>(3) << 28) + static_cast<u64>(mul(tone, 3 << 28)), 28) >> 1 : kOne30;
            noise_coloration_.set(g, r);
            hpf_.set(g, kOne31);  // resonance 0.5
        }
    }

    void set_frequency(u32 f0) { metallic_noise_.set(f0); }

    // ticks: where the clocked noise draws (both hats share the clock), noisiness Q31.
    void render(bool trigger, unsigned ticks, i32 noisiness, Random& random, i32* out) {
        if (trigger) envelope_ = level_;
        metallic_noise_.render(out);
        for (unsigned i = 0; i < kChunk; ++i) {
            i32 s = noise_coloration_.band_pass(out[i]);
            if (ticks & 1u) noise_sample_ = static_cast<i32>(random.word() - kHalfCycle) >> 5;  // GetFloat() - 0.5, Q27
            ticks >>= 1;
            s += mul(noisiness, noise_sample_ - s);
            envelope_ = mul(envelope_, envelope_ > 536870912 || !kTwoStage ? envelope_decay_ : cut_decay_);  // above 0.5
            out[i] = clamp(hpf_.high_pass(vca(s, envelope_)), -(1 << 29), 1 << 29) * 4;
        }
    }

 private:
    // Plaits' SwingVCA (s scaled 4 up, 0.1 down, into s / (1 + |s|), plus
    // 0.1) or LinearVCA; envelope Q30, Q27.
    static i32 vca(i32 s, i32 gain) {
        if (!kSwing) return mul(s, gain) * 2;
        const i32 x = s > 0 ? s * 2 : mul(s, 214748365) >> 1;  // 4 s or 0.1 s, Q26
        return mul((soft(x) >> 1) + 107374182, gain) >> 2;      // (s + 0.1) gain, Q30 x Q30 to Q27
    }

    i32 envelope_;      // Q30
    i32 noise_sample_;  // Q27
    MetallicNoise metallic_noise_;
    Svf noise_coloration_, hpf_;  // Q27
    // Per block.
    i32 envelope_decay_, cut_decay_, level_;
    u32 cutoff_;
};
}  // namespace drums

// Plaits' HiHatEngine, "analog hi-hat model". OUT: an 808-style hat, six
// square oscillators through a resonant band-pass and a swing VCA. AUX: a
// more metallic one, ring-modulated oscillators through a gentle band-pass,
// its envelope cut short below half. TIMBRE sets the filters' cutoff, MORPH
// the decay, HARMONICS how much clocked noise replaces the metallic noise.
// Each note strikes once.
class HiHatEngine {
 public:
    static const bool kPorted = true;

    void init() {
        hi_hat_1_.init();
        hi_hat_2_.init();
        random_.init();
        noise_clock_ = 0;
        trigger_ = false;
        f0_ = 0;
        harmonics_ = -1;
        held_.init();
    }

    void prepare(const Controls& c, u32) {
        trigger_ = (c.trigger & kTriggerRisingEdge) != 0;
        if (held_.same(c, 0)) return;
        hi_hat_1_.prepare(c.timbre, c.morph, c.accent);
        hi_hat_2_.prepare(c.timbre, c.morph, c.accent);
        if (c.harmonics != harmonics_) {
            harmonics_ = c.harmonics;
            noisiness_ = mul(c.harmonics, c.harmonics);
            f0_ = 0;
        }
    }

    // Both hats draw their clocked noise at the same ticks, OUT's first; an
    // unheard hat's draws are skipped.
    void render(unsigned chunk, u32 f0, i32* out, i32* aux, bool want_out, bool want_aux) {
        f0 = clampu(f0, drums::kMinDrumFrequency, drums::kMaxDrumFrequency);
        if (f0 != f0_) {
            f0_ = f0;
            noise_f_ = drums::noise_rate(f0, harmonics_);
            hi_hat_1_.set_frequency(f0);
            hi_hat_2_.set_frequency(f0);
        }
        unsigned ticks = 0, count = 0;
        for (unsigned i = 0; i < kChunk; ++i) {
            if (drums::clock_step(noise_clock_, noise_f_)) {
                ticks |= 1u << i;
                ++count;
            }
        }
        const bool trigger = trigger_ && chunk == 0;
        if (want_out) {
            hi_hat_1_.render(trigger, ticks, noisiness_, random_, out);
        } else {
            for (unsigned i = 0; i < kChunk; ++i) out[i] = 0;
            for (unsigned k = 0; k < count; ++k) random_.word();
        }
        if (want_aux) {
            hi_hat_2_.render(trigger, ticks, noisiness_, random_, aux);
        } else {
            for (unsigned i = 0; i < kChunk; ++i) aux[i] = 0;
            for (unsigned k = 0; k < count; ++k) random_.word();
        }
    }

 private:
    drums::HiHat<drums::SquareNoise, true, true, false> hi_hat_1_;
    drums::HiHat<drums::RingModNoise, false, false, true> hi_hat_2_;
    Random random_;
    u32 noise_clock_, noise_f_;
    bool trigger_;
    u32 f0_;
    i32 harmonics_, noisiness_;
    HeldControls held_;
};
}  // namespace weave
