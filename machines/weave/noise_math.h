#pragma once
// Arithmetic shared by Weave's noise engines (swarm.h, noise.h,
// particle.h): stmlib's random floats, reciprocals and inverse square roots
// without a division, values over wide ranges as a mantissa and an exponent,
// Plaits' NoteToFrequency range and stmlib's tangent approximations
// (stmlib/dsp/filter.h, OnePole::tan).
#include "fixed.h"

namespace weave {
namespace noise {
// 64-bit products only: the Blackfin's runtime has no 64-bit shifts by a
// variable count, so the shifts below are constant.
typedef __UINT64_TYPE__ u64;  // as opxy/types.hpp gives the others

// stmlib::Random::GetFloat() is the word converted to float: rounded to 24
// significant bits, to nearest, ties to even. The word it rounds to, as a
// Q32 fraction; 0xffffffff where it rounds up to 1.0.
inline u32 float_word(u32 w) {
    if (w < (1u << 24)) return w;
    const u32 drop = 8 - static_cast<u32>(__builtin_clz(w));  // 1..8 bits below the 24
    const u32 half = 1u << (drop - 1), rest = w & ((1u << drop) - 1), base = w - rest;
    if (rest > half || (rest == half && ((base >> drop) & 1u))) {
        const u32 up = base + (1u << drop);
        return up < base ? 0xffffffffu : up;
    }
    return base;
}

// fixed.h's Reciprocal of x without a division: a linear first guess at
// 1 / d (d = x normalised to 0.5..1, within 1/17) and three Newton steps,
// to about 2^-30. over() divides by it.
inline Reciprocal inverse(u32 x) {
    Reciprocal r;
    if (x == 0) x = 1;
    r.value = x;
    r.shift = static_cast<u32>(__builtin_clz(x));
    const u32 n = x << r.shift;
    if (n <= 0x80000001u) {  // d = 0.5 (to Q31): 1 / (2d) saturated
        r.scale = kOne31;
        return r;
    }
    const i32 d = static_cast<i32>(n >> 1);                                      // Q31
    i32 y = mul(static_cast<i32>(0xc0000000u - static_cast<u32>(d)), 2021161080);  // 32/17 (1.5 - d), Q30
    for (int k = 0; k < 3; ++k) y = opxy::q31::add(y, mul(y, kOne30 - mul(d, y)) * 2);
    r.scale = y;  // 1 / d in Q30 is 1 / (2d) in Q31
    return r;
}

// num / den in Q31 for num <= den (1.0 saturated): where in a sample an
// edge fell, without a division.
inline i32 fraction(u32 num, u32 den) {
    const i32 t = over(num, inverse(den));
    return t >= kOne30 ? kOne31 : t * 2;
}

// A positive value m 2^e with m normalised to 2^31..2^32 - 1, for the
// gains and rates whose range no single Q format spans.
struct Float {
    u32 m;
    i32 e;
};

inline Float make(u32 x, i32 e) {  // x 2^e
    if (x == 0) {
        const Float zero = {0x80000000u, -256};
        return zero;
    }
    const u32 s = static_cast<u32>(__builtin_clz(x));
    const Float f = {x << s, e - static_cast<i32>(s)};
    return f;
}

inline Float times(Float a, Float b) {
    const u64 p = static_cast<u64>(a.m) * b.m;  // 2^62..2^64
    const bool top = (p >> 63) != 0;
    const Float f = {top ? static_cast<u32>(p >> 32) : static_cast<u32>(p >> 31), a.e + b.e + (top ? 32 : 31)};
    return f;
}

// The value times 2^q, truncated, saturating at 0xffffffff.
inline u32 fixed_of(Float a, i32 q) {
    const i32 s = a.e + q;
    if (s > 0) return 0xffffffffu;
    if (s <= -32) return 0;
    return a.m >> -s;
}
// The same, saturating at the largest i32.
inline i32 signed_of(Float a, i32 q) {
    const u32 v = fixed_of(a, q);
    return v > static_cast<u32>(kOne31) ? kOne31 : static_cast<i32>(v);
}

// 1 / sqrt(a): the mantissa brought to 0.25..1 by an even exponent, a
// linear first guess on either half (within 2.3%) and three Newton steps.
inline Float rsqrt(Float a) {
    i32 e = a.e + 32;  // a = M 2^e, M = m / 2^32 in 0.5..1
    u32 m = a.m;
    if (e & 1) {
        m >>= 1;  // M / 2 in 0.25..0.5
        ++e;
        if (m == 0x40000000u) {
            const Float two = {0x80000000u, -30 - e / 2};
            return two;
        }
    }
    const i32 mq = static_cast<i32>(m >> 1);  // Q31
    i32 y = mq < kOne30 ? 1357334955 - mul(mq, 1229971259)  // 2.5282 - 2.291 M, Q29
                        : 959785079 - mul(mq, 434865439);   // 1.7877 - 0.81 M
    y *= 2;  // Q30
    for (int k = 0; k < 3; ++k) {
        const i32 factor = 1610612736 - mul(mul(y, y), mq);  // 1.5 - M y^2 / 2, Q30
        y = mul(y, factor) * 2;
    }
    const Float f = {static_cast<u32>(y) << 1, -31 - e / 2};
    return f;
}

// 2^(octaves / 2^24), from fixed.h's tables as transposition() reads them.
inline Float exp2(i32 octaves) {
    const u32 fraction = static_cast<u32>(octaves) & 0xffffffu;
    const u32 fine = (fraction >> 8) & 0xffu, weight = fraction & 0xffu;
    const i32 low = kExp2Fine[fine], high = kExp2Fine[fine + 1];
    const i32 fine_ratio = low + static_cast<i32>((static_cast<u32>(high - low) * weight) >> 8);
    const u32 mantissa = static_cast<u32>(mul(kExp2[fraction >> 16], fine_ratio) * 2);  // 2^fraction, Q30
    const Float f = {mantissa << 1, (octaves >> 24) - 31};
    return f;
}

// Plaits' NoteToFrequency holds its note within -119..136: frequencies at
// 44.1 kHz in Q32, and a frequency held there.
const u32 kNoteMinimum = 824;
const u32 kNoteMaximum = 2054588048u;
inline u32 note_range(u32 f) { return clampu(f, kNoteMinimum, kNoteMaximum); }

// f 2^(octaves / 2^24), Q32, saturating at limit (at most 0.5).
inline u32 transpose(u32 f, i32 octaves, u32 limit) {
    const u32 v = fixed_of(times(make(f, -32), exp2(octaves)), 32);
    return v > limit ? limit : v;
}

// stmlib's OnePole::tan approximations of tan(pi f), f in Q32 below 0.5:
// FREQUENCY_DIRTY, pi f + 0.3736 (pi f)^3, and FREQUENCY_ACCURATE, its
// polynomial to (pi f)^11. Q28.
inline i32 tan_dirty(u32 f) {
    const i32 x = mul(static_cast<i32>(f), 1686629713);  // pi f, Q30
    const i32 x2 = mul(x, x);                             // Q29
    return mul(x, (1 << 29) + mul(x2, 802299891));
}
inline i32 tan_accurate(u32 f) {
    const i32 x = mul(static_cast<i32>(f), 1686629713);  // Q30
    const i32 x2 = mul(x, x);                             // Q29
    i32 p = 10218596;                                     // Q30 from here
    p = 3114415 + mul(x2, p) * 4;
    p = 57309961 + mul(x2, p) * 4;
    p = 143228998 + mul(x2, p) * 4;
    p = 357911869 + mul(x2, p) * 4;
    return mul(x, (1 << 28) + mul(x2, p)) * 2;            // x (1 + x^2 p), Q28
}
}  // namespace noise
}  // namespace weave
