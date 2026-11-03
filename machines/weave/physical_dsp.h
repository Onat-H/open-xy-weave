#pragma once
// Building blocks of the physical models (string_model.h, modal.h), after
// stmlib and Plaits: the state-variable filter Plaits' strings and modes run
// on (stmlib/dsp/filter.h Svf, plaits/dsp/physical_modelling/resonator.h
// ResonatorSvf), its tangent approximations (OnePole::tan), Plaits' delay
// line (physical_modelling/delay_line.h) and a reciprocal without division,
// in fixed point. Coefficient work happens once per chunk and may use 64-bit
// products; the per-sample paths use 32-bit multiplies only.
#include "engines.h"

namespace weave {
namespace physical {
typedef __UINT64_TYPE__ u64;

// 1 / (2d) for d = normal / 2^32 in [0.5, 1), Q30 (0.5..1.0): a seed from
// 64 intervals of d (within 1/129) and two Newton steps, within 2^-27; with
// one step only (coarse), within 2^-14. The physical models take dozens of
// reciprocals a chunk, and the Blackfin divides a bit at a time.
inline i32 inverse(u32 normal, bool coarse = false) {
    static const i32 kSeed[64] = {  // 1 / (2 d) at each interval's harmonic middle, Q30
        1065418244, 1049152317, 1033375590, 1018066322, 1003204040, 988769449, 974744351, 961111563,
        947854852, 934958867, 922409084, 910191745, 898293814, 886702926, 875407347, 864395934,
        853658096, 843183764, 832963354, 822987745, 813248245, 803736570, 794444818, 785365448,
        776491263, 767815383, 759331235, 751032533, 742913262, 734967666, 727190230, 719575673,
        712118930, 704815146, 697659662, 690648007, 683775888, 677039180, 670433919, 663956297,
        657602648, 651369448, 645253303, 639250946, 633359233, 627575130, 621895717, 616318177,
        610839793, 605457945, 600170102, 594973825, 589866753, 584846611, 579911196, 575058383,
        570286114, 565592401, 560975320, 556433010, 551963669, 547565552, 543236970, 538976288};
    const i32 d = static_cast<i32>(normal >> 1);  // Q31
    i32 z = kSeed[(normal >> 25) & 63];
    z += mul(z, kOne30 - mul(d, z) * 2) * 2;
    if (!coarse) z += mul(z, kOne30 - mul(d, z) * 2) * 2;
    return z;
}

// num / den in Q31 for num <= den (any common format), saturating at 1.
inline i32 fraction(u32 num, u32 den) {
    if (num >= den) return kOne31;
    const unsigned shift = static_cast<unsigned>(__builtin_clz(den));
    const u64 q = (static_cast<u64>(num << shift) * static_cast<u32>(inverse(den << shift))) >> 30;
    return q >= static_cast<u64>(kOne31) ? kOne31 : static_cast<i32>(q);
}

// 1 / f in samples for a Q32 frequency f, Q21, saturating at 2^32 - 1.
inline u32 period(u32 f) {
    if (f == 0) f = 1;
    const unsigned shift = static_cast<unsigned>(__builtin_clz(f));
    const u64 p = (static_cast<u64>(inverse(f << shift)) << shift) >> 8;  // 2^(shift + 1) / 2d samples
    return p > 0xffffffffu ? 0xffffffffu : static_cast<u32>(p);
}

// f times a transposition, saturating at limit: Plaits' min(f *
// SemitonesToRatio(x), limit) for the filters' cutoffs, which, unlike
// transpose(), may start from above Plaits' maximum frequency.
inline u32 cutoff(u32 f, const Transposition& t, u32 limit) {
    const i32 down = 31 - t.shift;
    const u64 product = static_cast<u64>(f) * static_cast<u32>(t.mantissa);  // f 2^fraction / 2, Q63
    if (down <= 0) return product ? limit : 0;  // beyond 2^30: saturated whenever f is not 0
    const u64 scaled = down >= 64 ? 0 : product >> down;
    return scaled > limit ? limit : static_cast<u32>(scaled);
}

// stmlib's OnePole::tan, FREQUENCY_FAST, over f: pi + f^2 (a + b f^2), its
// coefficients fitted for 16 Hz to 16 kHz, Q25; f Q32 below 0.5.
inline i32 tan_fast_ratio(u32 f) {
    const u64 f2 = (static_cast<u64>(f) * f) >> 32;                                         // Q32
    const i32 inner = 339169760 + static_cast<i32>((static_cast<u64>(1871914112) * f2) >> 32);  // 10.108 + 55.787 f^2
    return 105414360 + static_cast<i32>((static_cast<u64>(inner) * f2) >> 32);
}
// FREQUENCY_DIRTY, for frequencies below 8 kHz: pi + 11.584 f^2, Q25.
inline i32 tan_dirty_ratio(u32 f) {
    const u64 f2 = (static_cast<u64>(f) * f) >> 32;
    return 105414360 + static_cast<i32>((static_cast<u64>(388692704) * f2) >> 32);
}
// tan(pi f) as f times one of the ratios above, Q28 (up to 4.6 at 0.4999).
inline i32 tan_of(u32 f, i32 ratio) { return static_cast<i32>((static_cast<u64>(ratio) * f) >> 29); }

// stmlib's Svf in the form v = g hp, with h = 1 / (1 + r g + g^2):
//   v = g h (in - s2) - (1 - h) s1,  bp = s1 + v,  s1 = bp + v,
//   lp = s2 + g bp,  s2 = lp + g bp.
// The same filter as Plaits' (g h (r + g) is 1 - h), with one multiply
// fewer, and every coefficient but g within 0..1. An error in 1 - h moves
// the poles' radius, not their angle: 1 - h comes from h within 2^-27, so
// even the narrowest modes (r g near 6e-7) keep their decay within a
// percent. The states and input share the engine's format.
struct Svf {
    i32 g;       // tan(pi f), Q28
    i32 gh, c1;  // g h and 1 - h, Q31
    i32 h;       // Q31, for an impulse given as g times its height
    i32 s1, s2;

    void reset() { s1 = s2 = 0; }
    // g Q28; r = 1 / resonance, Q31 (up to 2: Q 0.5).
    void set(i32 tan28, u64 r31) {
        g = tan28;
        const u64 sum = (static_cast<u64>(tan28) << 3) + r31;                        // g + r, Q31
        const u64 d = (static_cast<u64>(1) << 59) + static_cast<u64>(tan28) * sum;  // 1 + g (g + r), Q59
        const unsigned shift = static_cast<unsigned>(clz64(d));          // 0..4
        const i32 z = inverse(static_cast<u32>((d << shift) >> 32));              // 1 / d = z 2^(shift - 4)
        h = shift < 3 ? z >> (3 - shift) : shift == 3 ? z : z >= kOne30 ? kOne31 : z * 2;
        c1 = static_cast<i32>(0x80000000u - static_cast<u32>(h));
        gh = static_cast<i32>((static_cast<__INT64_TYPE__>(tan28) * h) >> 28);
    }
    // mul() rounds down: in v the two products' biases cancel, and g bp,
    // which s2 accumulates, gains half a step back. Otherwise s2 would drift
    // by its bias over each decay and leave a mode at an offset of a few
    // hundred steps instead of silence.
    i32 band_pass(i32 in) {
        const i32 v = mul(gh, in - s2) - mul(c1, s1);
        const i32 bp = s1 + v;
        s1 = bp + v;
        s2 += mul(g, bp) * 16 + 8;
        return bp;
    }
    i32 low_pass(i32 in) {
        const i32 v = mul(gh, in - s2) - mul(c1, s1);
        const i32 bp = s1 + v;
        s1 = bp + v;
        const i32 t = mul(g, bp) * 8 + 4;
        const i32 lp = s2 + t;
        s2 = lp + t;
        return lp;
    }
    // An impulse too high for the format, given as g times its height (Q28
    // times the format): h (g x) in place of g h x.
    i32 low_pass_impulse(i32 gx) {
        const i32 v = mul(h, gx) - mul(gh, s2) - mul(c1, s1);
        const i32 bp = s1 + v;
        s1 = bp + v;
        const i32 t = mul(g, bp) * 8 + 4;
        const i32 lp = s2 + t;
        s2 = lp + t;
        return lp;
    }
};

// Plaits' DelayLine, written backwards and read a delay behind the newest
// sample, Q26 (+-32) to the engine, held twice: all kSize samples in int16
// with 13 fractional bits (+-4, saturating; Plaits clamps the string at +-20,
// its samples stay below 1.4), the newest kNear also in int32. A read whose
// taps lie within the newest kNear takes the int32 copy: a high note's short
// string recirculates thousands of times a second, and int16 rounding there
// would build up to -40 dB within a second. A low note's long string passes
// rarely and reads the int16 copy, which keeps the memory near int16's.
template <unsigned kNear, unsigned kSize>
struct DelayLine {
    i32 near[kNear];
    i16 far[kSize];
    u32 write_ptr;
    i32 error;  // the last int16 rounding's residual, Q26

    void reset() {
        for (unsigned i = 0; i < kNear; ++i) near[i] = 0;
        for (unsigned i = 0; i < kSize; ++i) far[i] = 0;
        write_ptr = 0;
        error = 0;
    }
    // The sample written k writes ago (1 <= k <= kNear, or kSize from far).
    i32 newer(u32 k) const { return near[(write_ptr + k) & (kNear - 1)]; }
    i32 older(u32 k) const { return far[(write_ptr + k) & (kSize - 1)] * 8192; }
    // The int16 copy rounds with first-order error feedback: each sample
    // carries the last one's residual, so the rounding error falls by
    // 2 sin(pi f) at frequency f, below -26 dB at a long string's
    // fundamental. Plain rounding would let a slow decay stall in its dead
    // band, around -60 dB.
    void write(i32 s) {
        near[write_ptr & (kNear - 1)] = s;
        const i32 shaped = clamp(s + error, -(1 << 28), (1 << 28) - 4097);
        const i32 rounded = (shaped + 4096) >> 13;
        error = shaped - rounded * 8192;
        far[write_ptr] = static_cast<i16>(rounded);
        write_ptr = (write_ptr - 1) & (kSize - 1);
    }
    // A delay in samples, Q21; linear and Hermite interpolation.
    i32 read(u32 delay) const {
        const u32 k = delay >> 21;
        const bool recent = k >= 1 && k + 1 <= kNear;
        const i32 a = recent ? newer(k) : older(k), b = recent ? newer(k + 1) : older(k + 1);
        return a + mul(b - a, static_cast<i32>((delay & 0x1fffffu) << 10));
    }
    i32 read_hermite(u32 delay) const {
        const u32 k = delay >> 21;
        i32 xm1, x0, x1, x2;
        if (k >= 2 && k + 2 <= kNear) {
            xm1 = newer(k - 1), x0 = newer(k), x1 = newer(k + 1), x2 = newer(k + 2);
        } else {
            xm1 = older(k - 1), x0 = older(k), x1 = older(k + 1), x2 = older(k + 2);
        }
        const i32 f = static_cast<i32>((delay & 0x1fffffu) << 10);  // Q31
        const i32 c = (x1 - xm1) >> 1;
        const i32 v = x0 - x1;
        const i32 w = c + v;
        const i32 a = w + v + ((x2 - x0) >> 1);
        const i32 b_neg = w + a;
        return mul(mul(mul(a, f) - b_neg, f) + c, f) + x0;
    }
    // An allpass over a whole number of samples; coefficient Q31.
    i32 allpass(i32 s, u32 delay, i32 coefficient) {
        const i32 read = delay >= 1 && delay <= kNear ? newer(delay) : older(delay);
        const i32 written = s + mul(coefficient, read);
        write(written);
        return read - mul(written, coefficient);
    }
};
}  // namespace physical
}  // namespace weave
