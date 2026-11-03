#pragma once
// Plaits' DX7 unit conversions (plaits/dsp/fm/dx_units.h) that depend on
// the note, the controls or the modulations, in fixed point. Those a patch
// fixes on its own are computed once by tools/tables_six_op.py.
#include "fixed.h"

namespace weave {
namespace six_op {
typedef __UINT64_TYPE__ u64;

const u32 kPhaseOne = 1u << 31;  // 1.0 of an envelope or delay phase, Q31

// A positive number as a mantissa and a power of two: mantissa / 2^29 *
// 2^exponent, mantissa within 2^29..2^31 (1 to 4).
struct Scale {
    i32 mantissa;
    i32 exponent;
};

// Rounds x (Q24) to a multiple of unit, half to even: the float32 rounding
// Pow2Fast<1>'s 127 + x sees.
inline i32 round_even(i32 x, i32 unit) {
    const i32 low = x & -unit, rest = x - low;
    return rest > (unit >> 1) || (rest == (unit >> 1) && (low & unit)) ? low + unit : low;
}

// Plaits' Pow2Fast<1>, 2^floor(x) (1 + frac(x)): a piecewise linear 2^x, x
// in Q24. Plaits adds 127 to x in float32 first, which rounds x to 2^-17
// below 1 and to 2^-16 above.
inline Scale pow2_linear(i32 x) {
    x = round_even(x, x >= (1 << 24) ? 256 : 128);
    const Scale s = {(1 << 29) + ((x & 0xffffff) << 5), x >> 24};
    return s;
}

// Plaits' Pow2Fast<2>: 2^floor(x) (1 + f (0.6565 + 0.3435 f)), f = frac(x),
// x in Q24.
inline Scale pow2_quadratic(i32 x) {
    const i32 f = (x & 0xffffff) << 6;                 // Q30
    const i32 inner = 704911488 + mul(f, 737660608);   // 0.6565 + 0.3435 f, Q30
    const Scale s = {(1 << 29) + mul(f, inner), x >> 24};
    return s;
}

// a * b, each with a mantissa below 2: their product's mantissa is below 4.
inline Scale product(const Scale& a, const Scale& b) {
    const Scale s = {mul(a.mantissa * 2, b.mantissa * 2), a.exponent + b.exponent};
    return s;
}

// A Scale in Q27 (an operator's amplitude), held at Plaits' 4.0.
inline i32 amplitude(const Scale& s) {
    if (s.exponent >= 2) return 4 << 27;
    const i32 shift = 2 - s.exponent;
    return shift >= 31 ? 0 : s.mantissa >> shift;
}

// The MIDI note of a frequency at 44.1 kHz, Q16, rounded: Plaits' note, as
// the voice samples it for its scalings. log2 bit by bit (squaring), to
// about 2^-24 octave; a note's start only.
inline i32 note_of(u32 frequency) {
    if (frequency == 0) frequency = 1;
    const u32 shift = static_cast<u32>(__builtin_clz(frequency));
    u32 x = frequency << shift;  // 1..2, Q31
    i32 log2 = static_cast<i32>(31 - shift) << 24;
    for (i32 bit = 1 << 23; bit; bit >>= 1) {
        const u64 square = static_cast<u64>(x) * x;  // Q62
        if (square >> 63) {
            x = static_cast<u32>(square >> 32);
            log2 += bit;
        } else {
            x = static_cast<u32>(square >> 31);
        }
    }
    // 69 + 12 (log2 - log2(440 Hz in Q32 at 44.1 kHz)), the latter 25.3529 in Q24.
    return 69 * 65536 + (((log2 - 425350554) * 3 + 32) >> 6);
}

// Plaits' RateScaling, 2^(rate_scaling (note / 3 - 7) / 32) through
// Pow2Fast<1>, with its 0.33333: how much faster the envelopes of higher
// notes run.
inline Scale rate_scaling(i32 note, u32 scaling) {
    const i32 third = static_cast<i32>((static_cast<i64>(note) * 1431641472) >> 24);  // note * 0.33333, Q24
    const i64 x = (static_cast<i64>(third - (7 << 24)) * static_cast<i32>(scaling)) >> 5;
    return pow2_linear(static_cast<i32>(x));
}

// Plaits' KeyboardScaling: the level change away from the break point
// (curves -lin, -exp, +exp, +lin), in TL units, Q21 (0.125 TL is a level's
// 1.0 in Q24). note in Q16, the break point and depths 0..99.
inline i32 keyboard_scaling(i32 note, u32 break_point, u32 left_depth, u32 right_depth, u32 left_curve,
                            u32 right_curve) {
    const i32 x = note - static_cast<i32>(break_point + 15) * 65536;
    const u32 curve = x > 0 ? right_curve : left_curve;
    const i32 depth = static_cast<i32>(x > 0 ? right_depth : left_depth);
    const i32 t = minimum(absolute(x), 255 << 16);  // semitones, Q16, within reach of the curves
    i32 scaled;
    if (curve == 1 || curve == 2) {
        // min(t 0.010467, 1)^3 * 96 * depth * 0.02677.
        const i32 u = minimum(mul(minimum(t, 96 << 16) << 8, 1438573568), kOne30);  // Q30
        const i32 cube = mul(mul(u, u) * 2, u) * 2;
        scaled = mul(cube, depth * 10779026);
    } else {
        scaled = mul(t * depth, 1839620352);  // t * depth * 0.02677
    }
    return curve < 2 ? -scaled : scaled;
}

// Plaits' NormalizeVelocity, 16 (cube root of velocity - 0.918) through its
// table, velocity Q31; TL units, Q21.
inline i32 normalized_velocity(i32 velocity) {
    const u32 v = static_cast<u32>(unipolar(velocity));
    const u32 index = v >> 27;
    const i32 fraction = static_cast<i32>((v << 4) & 0x7fffffffu);
    const i32 a = kSixOpCubeRoot[index], b = kSixOpCubeRoot[index + 1];
    return (a + mul(b - a, fraction) - 985694976) >> 5;  // - 0.918, Q30 to Q21 * 16
}

// 2^x of x in octaves (Q24) times f, a Q32 frequency, saturating: the
// pitch envelope and LFO on the voice's frequency, to about 1e-9.
inline u32 exp2_times(u32 f, i32 octaves) {
    if (octaves == 0) return f;
    const u32 fraction = static_cast<u32>(octaves) & 0xffffffu;
    const u32 fine = (fraction >> 8) & 0xffu, weight = fraction & 0xffu;
    const i32 low = kExp2Fine[fine], high = kExp2Fine[fine + 1];
    const i32 fine_ratio = low + static_cast<i32>((static_cast<u32>(high - low) * weight) >> 8);
    const u64 mantissa = static_cast<u64>(mul(kExp2[fraction >> 16], fine_ratio)) * 2;  // 1..2, Q30
    const i32 shift = 30 - (octaves >> 24);
    if (shift <= 0) return 0xffffffffu;
    const u64 product = (static_cast<u64>(f) * mantissa) >> (shift >= 63 ? 63 : shift);
    return product > 0xffffffffu ? 0xffffffffu : static_cast<u32>(product);
}

// stmlib's SoftClip, x (27 + x^2) / (27 + 9 x^2) within +-3 and +-1 beyond,
// through its table (its division has no instruction here); x in Q28, Q29.
inline i32 soft_clip(i32 x) {
    const i32 ax = absolute(x);
    if (ax >= 4 << 28) return x < 0 ? -kOne29 : kOne29;
    const u32 index = static_cast<u32>(ax) >> 22;
    const i32 a = kSixOpSoftClip[index], b = kSixOpSoftClip[index + 1];
    const i32 y = (a + mul(b - a, (ax & 0x3fffff) << 9)) >> 1;
    return x < 0 ? -y : y;
}
}  // namespace six_op
}  // namespace weave
