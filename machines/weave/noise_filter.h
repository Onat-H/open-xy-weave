#pragma once
// stmlib's Svf (stmlib/dsp/filter.h) for Weave's noise engines, and an edge
// timer without a division.
#include "noise_math.h"

namespace weave {
namespace noise {
// stmlib's zero-delay-feedback state variable filter. Plaits sets
// g = tan(pi f), r = 1 / q and h = 1 / (1 + r g + g^2) and steps
//   hp = (in - (r + g) s1 - s2) h,  bp = g hp + s1,  s1 = g hp + bp,
//   lp = g bp + s2,  s2 = g bp + lp.
// The port folds h into its coefficients, G = g h and K = 1 - h = G (r + g),
// both within 0..1, so that g hp = G (in - s2) - K s1 needs no wide factor;
// K's rounding moves only the damping. Signals are Q22 (±512); the states
// are held within ±64, five times the loudest Plaits renders (noise at 8 Hz),
// which keeps every intermediate inside 32 bits whatever the input.
struct SvfCoefficients {
    i32 g;       // tan(pi f), Q31, times 2^shift
    u32 shift;   // 0 below f = 0.25, where tan(pi f) passes 1
    i32 G, K;    // Q31
    i32 r;       // 1 / q, Q29, held below 4 (only the high-pass output uses it)
};

// g in Q28 (below 8), r in Q25 (below 64): one reciprocal, without a division.
inline SvfCoefficients svf_coefficients(i32 g28, u32 r25) {
    SvfCoefficients c;
    const u64 gg = static_cast<u64>(static_cast<u32>(g28));
    const u64 d = (1ull << 53) + static_cast<u64>(r25) * gg + ((gg * gg) >> 3);  // 1 + r g + g^2, Q53
    const u32 high = static_cast<u32>(d >> 32), low = static_cast<u32>(d);       // high from 2^21
    const u32 s = static_cast<u32>(__builtin_clz(high));                         // at most 10
    const u32 top = s ? (high << s) | (low >> (32 - s)) : high;                  // d's top 32 bits
    const i32 h = inverse(top).scale >> (10 - s);                                // Q31
    c.G = mul(g28, h) * 8;
    c.K = kOne31 - h;
    if (g28 < (1 << 28)) {
        c.g = g28 * 8;
        c.shift = 0;
    } else {
        c.shift = g28 < (1 << 29) ? 1 : g28 < (1 << 30) ? 2 : 3;
        c.g = g28 * (8 >> c.shift);
    }
    c.r = r25 < (1u << 27) ? static_cast<i32>(r25 << 4) : kOne31;
    return c;
}

struct Svf : SvfCoefficients {
    static const i32 kLimit = 1 << 28;  // ±64 in Q22

    i32 s1, s2;  // Q22

    void reset() { s1 = s2 = 0; }
    void set(const SvfCoefficients& c) { static_cast<SvfCoefficients&>(*this) = c; }
    void set(i32 g28, u32 r25) { set(svf_coefficients(g28, r25)); }
    // stmlib's Init: f 0.01, q 100, FREQUENCY_DIRTY.
    void init() {
        set(tan_dirty(42949673), 335544);
        reset();
    }

    // One sample of in (Q22, within ±64): the band-pass output, the low-pass
    // one in lp.
    i32 process(i32 in, i32& lp) {
        const i32 v1 = mul(G, in - s2) - mul(K, s1);  // g hp
        const i32 bp = v1 + s1;
        s1 = clamp(bp + v1, -kLimit, kLimit);
        i32 v2 = mul(g, bp);  // g bp
        if (shift) v2 = clamp(v2, -(3 << 28) >> shift, (3 << 28) >> shift) * (1 << shift);
        lp = v2 + s2;
        s2 = clamp(lp + v2, -kLimit, kLimit);
        return bp;
    }
    // The high-pass output of the sample process() just stepped, over 4:
    // hp = in - r bp - lp.
    i32 high_pass_quarter(i32 in, i32 bp, i32 lp) const { return (in >> 2) - mul(r, bp) - (lp >> 2); }
};

// Where in a sample an edge fell, as fixed.h's EdgeTimer, without a
// division: while the frequency holds over a chunk, through its
// reciprocal; while it moves, exactly at each edge.
struct EdgeClock {
    Reciprocal r;
    bool moving;

    void init() {
        r = inverse(1);
        moving = true;
    }
    void prepare(u32 from, u32 to) {
        moving = from != to;
        if (!moving && to != r.value) r = inverse(to);
    }
    // num / frequency in Q31, num <= frequency.
    i32 at(u32 num, u32 frequency) const {
        if (moving) return fraction(num, frequency);
        const i32 t = over(num, r);
        return t >= kOne30 ? kOne31 : t * 2;
    }
};

// stmlib::ParameterInterpolator over a chunk, landing on its target at the
// chunk's last sample, so a held control stops moving.
struct Glide {
    i32 value, step, target;
    unsigned count;
    Glide(i32 from, i32 to) : value(from), step((to - from) / static_cast<i32>(kChunk)), target(to), count(0) {}
    i32 next() {
        value = ++count == kChunk ? target : value + step;
        return value;
    }
};
}  // namespace noise
}  // namespace weave
