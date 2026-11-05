#pragma once
// The building blocks of Plaits' drum models (plaits/dsp/drums), in fixed
// point: stmlib's Svf and OnePole filters (stmlib/dsp/filter.h) with their
// tangent approximations, the rational clippers the drums use instead of
// tanh, Plaits' Oscillator for the hi-hat's ring modulator, and a
// division-free reciprocal for the quotients the drums take every sample.
#include "engines.h"

namespace weave {
namespace drums {
typedef __UINT64_TYPE__ u64;

// The drums' frequency range: up to Plaits' highest note (0.4407 cycles a
// sample), and down to 4 Hz, below which the bass drum's excitation gain
// (0.001 / f0) would outgrow its format; Plaits goes on to 0.01 Hz.
const u32 kMinDrumFrequency = 389566u;
const u32 kMaxDrumFrequency = 1892792087u;

// x 2^(semitones / 12) for a transposition, saturating at limit.
inline u32 times(u32 x, const Transposition& t, u32 limit) {
    const u32 scaled = static_cast<u32>(mul(static_cast<i32>(x >> 1), t.mantissa));  // x 2^fraction / 4
    const i32 shift = t.shift + 1;
    if (shift <= 0) return shift <= -31 ? 0 : scaled >> -shift;
    if (shift >= 31 || scaled > (limit >> shift)) return limit;
    return scaled << shift;
}

// 1 / x without a division, for the quotients taken every sample: x
// normalised to d in [0.5, 1), a seed for 1 / (2d) from a table of 256
// (within 2^-9), and one Newton step, which squares the error: about 4e-6.
// Every quotient the drums take this way needs no more: an error in the
// resonators' h = 1 / (1 + r g + g^2) moves their decay by the same relative
// amount. The result works with fixed.h's over().
inline Reciprocal inverse(u32 x) {
    Reciprocal r;
    if (x == 0) x = 1;
    r.value = x;
    r.shift = static_cast<u32>(clz32(x));
    const u32 normal = x << r.shift;
    const i32 d = static_cast<i32>(normal >> 1);  // Q31
    const i32 z = static_cast<i32>(kBassDrumInverse[(normal >> 23) & 255]) << 15;  // Q31
    r.scale = z + mul(z, (kOne30 - mul(d, z)) * 2);
    return r;
}

// A quotient within 0..1 from over() (Q30) in Q31, 1.0 held just below.
inline i32 unit_of(i32 q30) { return q30 >= kOne30 ? kOne31 : q30 * 2; }

// x / (1 + |x|) for x in Q26 (|x| < 32), Q31: the shape of Plaits' diodes,
// transistor VCAs and distorted sines.
// Per sample in the hi-hat and the bass drum: always inlined, which spares
// the call its stack and its jump.
__attribute__((always_inline)) inline i32 soft(i32 x) {
    const u32 a = static_cast<u32>(x < 0 ? -x : x);
    const i32 y = unit_of(over(a, inverse(a + (1u << 26))));
    return x < 0 ? -y : y;
}

// stmlib's SoftClip of x in Q26: x (27 + x^2) / (27 + 9 x^2) within +-3,
// +-1 beyond; Q31. The rational is tabulated at 257 points over 0..3 and
// read linearly, within 1e-5.
inline i32 soft_clip(i32 x) {
    if (x >= 3 << 26) return kOne31;
    if (x <= -(3 << 26)) return -kOne31;
    const u32 p = static_cast<u32>(mul(x < 0 ? -x : x, 178956971));  // |x| 256 / 3, Q16
    const u32 i = p >> 16;
    const i32 a = kBassDrumSoftLimit[i], b = kBassDrumSoftLimit[i + 1];
    const i32 y = a + mul(b - a, static_cast<i32>((p & 0xffffu) << 15));
    return x < 0 ? -y : y;
}

// 2^31 * 2^q / x for x >= 2^q, Q31: one 32-bit division (fixed.h's
// reciprocal of x's leading 32 bits), for coefficients set once per chunk.
inline i32 inverse_q31(u64 x, int q) {
    const int n = clz64(x);
    const Reciprocal r = reciprocal(static_cast<u32>((x << n) >> 32));  // 2^62 / mantissa
    const int shift = 63 - q - n;
    return shift <= 0 ? r.scale : shift >= 31 ? 0 : r.scale >> shift;
}

// 1 - x for a per-sample decay's small x (Q31), as Plaits' float holds it:
// near 1.0 a float keeps 24 bits, so x rounds to a multiple of 2^-24. That
// moves a decay's rate by up to 1e-4, which an FM envelope integrates into
// the phase.
inline i32 float_decay(i32 x) { return kOne31 - ((x + 64) & ~127); }

// stmlib's OnePole::tan approximations of tan(pi f), f in Q32 up to 0.5.
// DIRTY, per sample: g in Q29 (at most 3.02).
inline i32 tan_dirty(u32 f) {
    const i32 f31 = static_cast<i32>(f >> 1);
    // f (pi + 0.3736 pi^3 f^2), the factor (up to 6) split in two, as it
    // exceeds Q29's range above f = 0.27.
    const i32 cubic = mul(mul(f31, f31), 1554770775) * 4;  // 0.3736 pi^3 f^2, Q29
    return mul(f31, 1686629713) + mul(f31, cubic);
}
// FAST, per chunk: g in Q28 (at most 4.58).
inline i32 tan_fast(u32 f) {
    const u32 x = f >> 1, x2 = static_cast<u32>(wide(x, x) >> 31);  // Q31
    u64 t = 2713358080u + (wide(static_cast<u64>(14975312896ull), x2) >> 31);           // 3.260e-1 pi^3 + 1.823e-1 pi^5 f^2, Q28
    t = 843314880u + (wide(t, x2) >> 31);                              // pi + f^2 (...), Q28
    return static_cast<i32>(wide(t, x) >> 31);
}
// ACCURATE, per chunk: g in Q28, f at most 0.4.
inline i32 tan_accurate(u32 f) {
    const u32 x = f >> 1, x2 = static_cast<u32>(wide(x, x) >> 31);  // Q31
    u64 t = 46974251008ull;                                            // Horner from 9.5168091e-3 pi^11, Q24
    t = 1450592256u + (wide(t, x2) >> 31);                             // 2.900525e-3 pi^9
    t = 2704576256u + (wide(t, x2) >> 31);                             // 5.33740603e-2 pi^7
    t = 684857728u + (wide(t, x2) >> 31);                              // 1.333923995e-1 pi^5
    t = 173398656u + (wide(t, x2) >> 31);                              // 3.333314036e-1 pi^3
    t = 52707180u + (wide(t, x2) >> 31);                               // pi
    return static_cast<i32>((wide(t, x) >> 31) << 4);
}

// The scale of a filter's coefficients: they are stored as Q31 fractions of
// unit (1, 2, 4 or 8), the smallest that holds them, so low frequencies keep
// their precision while g reaches 4.6 near Nyquist.
inline unsigned unit_shift(u64 q28) {
    unsigned k = 0;
    while (k < 3 && q28 >= (static_cast<u64>(1) << (28 + k))) ++k;
    return k;
}

// stmlib's Svf, the trapezoidal state-variable filter: g = tan(pi f), r the
// inverse resonance, h = 1 / (1 + r g + g^2). g and r + g are Q31 fractions
// of unit, h Q31; the signal's Q format is the caller's. Near Nyquist
// (r + g) s1 outgrows the states' range: hp is then found at the
// coefficients' scale, its input divided by unit.
// x 2^shift, wrapping as a multiply does, without Blackfin's slower multiply.
inline i32 scaled_up(i32 x, i32 shift) { return static_cast<i32>(static_cast<u32>(x) << shift); }

struct Svf {
    i32 g, rg, h, shift;  // unit = 2^shift
    i32 state_1, state_2;

    void init() {
        state_1 = state_2 = 0;
        set(tan_dirty(42949673) >> 1, 10737418);  // stmlib's f 0.01, resonance 100
    }
    // g Q28, r = 1 / resonance Q30 (up to 2); one division, per chunk.
    void set(i32 g28, i32 r30) {
        const unsigned k = unit_shift(static_cast<u64>(g28) + static_cast<u64>(r30 >> 2));
        shift = static_cast<i32>(k);
        g = g28 * (8 >> k);
        rg = (k == 0 ? r30 * 2 : r30 >> (k - 1)) + g;
        // 1 + r g + g^2 = 1 + g (r + g), from the stored values: Q(62 - 2k).
        const u64 d = (static_cast<u64>(1) << (62 - 2 * k)) + wide(static_cast<u32>(g), static_cast<u32>(rg));
        h = inverse_q31(d, 62 - 2 * static_cast<int>(k));
    }
    i32 high_pass_of(i32 in) const { return scaled_up(mul(((in - state_2) >> shift) - mul(rg, state_1), h), shift); }
    // One sample; the band-pass and low-pass outputs.
    void process(i32 in, i32& hp, i32& bp, i32& lp) {
        hp = high_pass_of(in);
        const i32 ghp = scaled_up(mul(g, hp), shift);
        bp = ghp + state_1;
        state_1 = ghp + bp;
        const i32 gbp = scaled_up(mul(g, bp), shift);
        lp = gbp + state_2;
        state_2 = gbp + lp;
    }
    i32 band_pass(i32 in) {
        i32 hp, bp, lp;
        process(in, hp, bp, lp);
        return bp;
    }
    i32 low_pass(i32 in) {
        i32 hp, bp, lp;
        process(in, hp, bp, lp);
        return lp;
    }
    i32 high_pass(i32 in) {
        i32 hp, bp, lp;
        process(in, hp, bp, lp);
        return hp;
    }
};

// stmlib's OnePole: lp = (g in + state) / (1 + g), g = tan(pi f).
struct OnePole {
    i32 g, gi, shift;  // g a Q31 fraction of 2^shift, gi = 1 / (1 + g) Q31
    i32 state;

    void init() {
        state = 0;
        set(tan_dirty(42949673) >> 1);  // stmlib's f 0.01
    }
    // g Q28; one division, per chunk.
    void set(i32 g28) {
        const unsigned k = unit_shift(static_cast<u64>(g28));
        shift = static_cast<i32>(k);
        g = g28 * (8 >> k);
        gi = inverse_q31((static_cast<u64>(1) << 28) + static_cast<u64>(g28), 28);
    }
    i32 low_pass(i32 in) {
        const i32 lp = mul(scaled_up(mul(g, in), shift) + state, gi);
        state = scaled_up(mul(g, in - lp), shift) + lp;
        return lp;
    }
    i32 high_pass(i32 in) { return in - low_pass(in); }
};

// stmlib's Random advanced by n draws at once: the generator's n-th power,
// a * x + c, for an engine that skips an unheard output's noise.
inline void skip(Random& random, u32 a, u32 c) { random.state = random.state * a + c; }
const u32 kSkip16A = 2001863745u, kSkip16C = 2210837584u;  // 16 draws
const u32 kSkip32A = 666245249u, kSkip32C = 95141024u;     // 32 draws

// Plaits' Oscillator (plaits/dsp/oscillator/oscillator.h) with
// OSCILLATOR_SHAPE_SAW or OSCILLATOR_SHAPE_SQUARE at a width of 0.5 (all the
// hi-hat needs), without external FM: polyBLEP edges, the frequency ramped
// from the last chunk's. Q29 output.
class Oscillator {
 public:
    void init() {
        phase_ = kHalfCycle;
        next_sample_ = 0;
        high_ = true;
        frequency_ = 4294967;  // 0.001
        edge_.init();
    }

    template <bool square>
    void render(u32 frequency, i32* out) {
        frequency = clampu(frequency, kMinFrequency, kMaxFrequency);
        edge_.prepare(frequency_, frequency);
        Ramp fm(static_cast<i32>(frequency_), static_cast<i32>(frequency));
        i32 next_sample = next_sample_;
        for (unsigned i = 0; i < kChunk; ++i) {
            i32 this_sample = next_sample;
            next_sample = 0;
            const u32 f = static_cast<u32>(fm.next());
            const u32 previous = phase_;
            phase_ += f;
            const bool wrapped = phase_ < previous;
            if (square) {
                // Plaits compares the unwrapped phase: past 1.0 it is above the width.
                const bool high = wrapped || phase_ >= kHalfCycle;
                if (high_ != high) {
                    const i32 t = edge_.at(phase_ - kHalfCycle, f);
                    this_sample += this_blep(t) >> 1;
                    next_sample += next_blep(t) >> 1;
                    high_ = high;
                }
            }
            if (wrapped) {
                const i32 t = edge_.at(phase_, f);
                this_sample -= this_blep(t) >> 1;
                next_sample -= next_blep(t) >> 1;
                high_ = false;
            }
            if (square) {
                next_sample += phase_ < kHalfCycle ? 0 : kOne30;
            } else {
                next_sample += static_cast<i32>(phase_ >> 2);
            }
            out[i] = this_sample - kOne29;  // 2 x - 1: Q30 to Q29
        }
        frequency_ = static_cast<u32>(fm.value);
        next_sample_ = next_sample;
    }

 private:
    u32 phase_;
    i32 next_sample_;  // Q30
    bool high_;
    u32 frequency_;
    EdgeTimer edge_;
};
}  // namespace drums
}  // namespace weave
