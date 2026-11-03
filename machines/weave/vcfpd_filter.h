#pragma once
// stmlib's Svf, OnePole::tan<FREQUENCY_FAST> and SoftClip
// (stmlib/dsp/filter.h, dsp.h), in fixed point, for the VA-VCF engine.
// Plaits sets the filters' coefficients every sample, each with two
// divisions; here they come from a reciprocal table instead.
#include "engines.h"

namespace weave {
namespace vcfpd {
// A Q30 table read linearly at a Q16 weight.
inline i32 lerp30(const i32* table, u32 index, u32 weight) {
    const i32 a = table[index], b = table[index + 1];
    return a + mul(b - a, static_cast<i32>(weight << 15));
}

// stmlib's SoftClip: x (27 + x^2) / (27 + 9 x^2) within +-3, +-1 beyond.
// x Q23 (as the filters' signals), Q29; odd, tabulated over 0..4.
inline i32 soft_clip(i32 x) {
    const u32 a = x < 0 ? 0u - static_cast<u32>(x) : static_cast<u32>(x);
    if (a >= (4u << 23)) return x < 0 ? -kOne29 : kOne29;
    const i32 y = lerp30(kVcfSoftClip, a >> 15, (a & 0x7fffu) << 1) >> 1;
    return x < 0 ? -y : y;
}

// 1 / x for x > 0: x's mantissa normalised to [1, 2), its reciprocal read
// from kVcfReciprocal (within 4e-6) and shifted back. bits = 61 - qx - qy
// for x in Qqx and the result in Qqy, and must be at least x's leading
// zeros: callers bound x.
inline i32 inverse(u32 x, u32 bits) {
    const u32 zeros = static_cast<u32>(__builtin_clz(x));
    const u32 m = x << zeros;  // 2^31..2^32 - 1
    return lerp30(kVcfReciprocal, (m >> 23) & 0xffu, (m >> 7) & 0xffffu) >> (bits - zeros);
}

// stmlib's OnePole::tan<FREQUENCY_FAST>, f (pi + f^2 (a + b f^2)) with
// coefficients fitted for 16 Hz to 16 kHz: f in Q31 within 0..0.25, Q31.
inline i32 tan_fast(i32 f) {
    const i32 f2 = mul(f, f);
    const i32 inner = 678339520 + mul(f2, 1871914112) * 2;  // 3.260e-1 pi^3 + 1.823e-1 pi^5 f^2, Q26
    const i32 k = 1686629717 + mul(f2, inner) * 8;           // pi + f^2 inner, Q29
    return mul(f, k) * 4;
}

// An Svf's coefficients: g = tan(pi f), r + g with r = 1 / resonance, and
// h = 1 / (1 + r g + g^2), as stmlib's set_f_q computes them.
struct SvfCoefficients {
    i32 g;   // Q31
    i32 rg;  // Q29
    i32 h;   // Q30

    // r Q29 (0.02..2), g2 = g^2 Q29.
    void set(i32 g31, i32 g2, i32 r) {
        g = g31;
        rg = r + (g31 >> 2);
        h = inverse(static_cast<u32>(kOne29 + mul(r, g31) + g2), 2);  // 1..4 in Q29 to Q30
    }
};

// stmlib's Svf (the zero-delay-feedback state-variable filter) in Q23: a
// resonance of 48 rings up to about 60 times its soft-clipped input, and
// Q23 holds 256 while keeping the low cutoffs' small steps (2 g hp, about
// 0.002 hp at 14 Hz) 23 bits deep. Every value saturates near 128, where
// Plaits' floats would grow on, so that no sum overflows.
struct Svf {
    i32 state_1, state_2;

    void init() { state_1 = state_2 = 0; }

    // in Q23; the low-pass and high-pass outputs, Q23.
    void process(i32 in, const SvfCoefficients& c, i32& lp, i32& hp) {
        const i32 x = (in >> 2) - mul(c.rg, state_1) - (state_2 >> 2);  // Q21, within 513
        hp = clamp(mul(x, c.h), -kSignal20, kSignal20) * 8;
        const i32 v = mul(c.g, hp);
        const i32 bp = clamp(state_1 + v, -kSignal, kSignal);
        state_1 = clamp(bp + v, -kState, kState);
        const i32 w = mul(c.g, bp);
        lp = clamp(state_2 + w, -kState, kState);
        state_2 = clamp(lp + w, -kState, kState);
    }

    // 128 and 127 in Q23, and 127 in Q20.
    static const i32 kState = 1 << 30, kSignal = 127 << 23, kSignal20 = 127 << 20;
};

// stmlib::ParameterInterpolator over a chunk whose state lands on the
// target, as Plaits' float one does to within its rounding (weave::Ramp's
// truncated step would leave it up to 15 steps short for good).
struct Glide {
    Ramp ramp;
    i32* state;
    i32 target;

    Glide(i32* s, i32 t) : ramp(*s, t), state(s), target(t) {}
    ~Glide() { *state = target; }
    i32 next() { return ramp.next(); }
    bool moving() const { return ramp.step != 0; }
};
}  // namespace vcfpd
}  // namespace weave
