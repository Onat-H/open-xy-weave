#pragma once
// Fixed-point building blocks for the Plaits port. Plaits computes in float;
// the OP-XY's Blackfin has no FPU, so every quantity here is an integer:
//   phase, frequency, pulse width   u32 Q32 cycles (1.0 wraps to 0)
//   oscillator state                i32 Q30 (1.0 = 1 << 30)
//   waveforms between stages        i32 Q29 (1.0 = 1 << 29), headroom for overshoot
//   amounts, gains, BLEP shapes     i32 Q31 (0..1 as 0..0x7fffffff)
// Division has no instruction either: it appears only at waveform edges and
// once per control block, never once per sample.
#include <opxy/math/Q31.hpp>
#include "tables.h"

namespace weave {
using opxy::i16;
using opxy::i32;
using opxy::i64;
using opxy::u32;
typedef __UINT64_TYPE__ u64;

const i32 kOne29 = 1 << 29;
const i32 kOne30 = 1 << 30;
const i32 kOne31 = 0x7fffffff;
const u32 kHalfCycle = 0x80000000u;
const u32 kMaxFrequency = 1u << 30;  // Plaits' kMaxFrequency, 0.25 cycles per sample
const u32 kMinFrequency = 4295;      // Plaits' kMinFrequency, 1e-6 cycles per sample

inline i32 mul(i32 a, i32 b) { return opxy::q31::multiply(a, b); }  // a * b / 2^31
inline i32 clamp(i32 x, i32 low, i32 high) { return x < low ? low : x > high ? high : x; }
inline u32 clampu(u32 x, u32 low, u32 high) { return x < low ? low : x > high ? high : x; }
inline i32 maximum(i32 a, i32 b) { return a > b ? a : b; }
inline i32 minimum(i32 a, i32 b) { return a < b ? a : b; }
inline i32 absolute(i32 x) { return x < 0 ? -x : x; }
// The OP-XY build links no libgcc helpers (the SDK's macOS toolchain has
// none), so nothing here may need one: no __builtin_clz and no product of
// two 64-bit values.

// Leading zeros of x, 32 for 0: Blackfin's SIGNBITS (__builtin_clrsb), one
// instruction, where __builtin_clz calls a helper.
inline int clz32(u32 x) { return static_cast<i32>(x) < 0 ? 0 : __builtin_clrsb(static_cast<i32>(x)) + 1; }
// Leading zeros of a nonzero 64-bit value.
inline int clz64(u64 x) {
    const u32 high = static_cast<u32>(x >> 32);
    return high ? clz32(high) : 32 + clz32(static_cast<u32>(x));
}
// a b exactly. The high word comes from Blackfin's Q31 multiply, the low
// word from a 32-bit one. Only -2^31 squared saturates the Q31 product; bit
// 31 of the low word, which the high word's lowest bit must match, corrects
// it.
inline i64 wide(i32 a, i32 b) {
    const i32 q = mul(a, b);  // floor(a b / 2^31)
    const u32 low = static_cast<u32>(a) * static_cast<u32>(b);
    const i32 high = (q >> 1) + ((q ^ static_cast<i32>(low >> 31)) & 1);  // floor(a b / 2^32)
    return static_cast<i64>(static_cast<u64>(static_cast<u32>(high)) << 32 | low);
}
// a b exactly, unsigned: the signed product plus the words a sign took away.
inline u64 wide(u32 a, u32 b) {
    const u32 lost = (static_cast<i32>(a) < 0 ? b : 0) + (static_cast<i32>(b) < 0 ? a : 0);
    return static_cast<u64>(wide(static_cast<i32>(a), static_cast<i32>(b))) + (static_cast<u64>(lost) << 32);
}
// a b for a product below 2^64.
inline u64 wide(u64 a, u32 b) {
    return wide(static_cast<u32>(a), b) + (static_cast<u64>(static_cast<u32>(a >> 32) * b) << 32);
}
// a + b, saturating at the i32 range: one instruction on the Blackfin.
inline i32 add_saturating(i32 a, i32 b) { return opxy::q31::add(a, b); }
// A Q31 control from the OP-XY: 0..1, never negative.
inline i32 unipolar(i32 q31) { return q31 < 0 ? 0 : q31; }

// num / den in Q31, for 0 <= num: saturates to 1.0 when num >= den (and for
// den 0). One 32-bit division with a 16-bit divisor, about 2^-15 precision.
inline i32 ratio(u32 num, u32 den) {
    if (num >= den) return kOne31;
    const u32 shift = static_cast<u32>(clz32(den));
    const u32 divisor = (den << shift) >> 16;  // 2^15..2^16 - 1
    const u32 quotient = (num << shift) / (divisor + 1);
    return quotient >= 65536u ? kOne31 : static_cast<i32>(quotient << 15);
}

// The reciprocal of a Q32 fraction x, as a normalising shift (x << shift is
// d in [0.5, 1)) and scale = 1 / (2d) in Q31, applied by over() below.
// Computed per chunk, only when x changes: one division and one Newton step.
struct Reciprocal {
    u32 value;
    u32 shift;
    i32 scale;
};

inline Reciprocal reciprocal(u32 x) {
    Reciprocal r;
    if (x == 0) x = 1;
    r.value = x;
    r.shift = static_cast<u32>(clz32(x));
    const u32 normal = x << r.shift;  // 2^31..2^32 - 1: d = normal / 2^32 in [0.5, 1)
    u32 seed = (0xffffffffu / (normal >> 16)) << 14;  // about 2^62 / normal = 1 / (2d) in Q31
    i32 scale = seed > static_cast<u32>(kOne31) ? kOne31 : static_cast<i32>(seed);
    const i32 product = mul(static_cast<i32>(normal >> 1), scale);  // d / (2d) = 0.5 in Q31
    scale += mul(scale, (kOne30 - product) * 2);
    r.scale = scale < 0 ? kOne31 : scale;
    return r;
}

// num / x in Q30 through x's reciprocal, one multiply; 1.0 for num >= x.
inline i32 over(u32 num, const Reciprocal& r) {
    if (num >= r.value) return kOne30;
    return mul(static_cast<i32>((num << r.shift) >> 1), r.scale);
}

// Where in a sample an edge fell, t = num / frequency in Q31, through the
// reciprocal of the chunk's frequency: a multiply instead of a division,
// recomputed only when the frequency changes. While the frequency moves by
// more than a sixteenth within the chunk (a note's first chunk, a jump),
// edges divide exactly.
struct EdgeTimer {
    Reciprocal r;
    bool exact;

    void init() {
        r = reciprocal(1);
        exact = true;
    }
    void prepare(u32 from, u32 to) {
        if (to != r.value) r = reciprocal(to);
        exact = (from > to ? from - to : to - from) > (to >> 4);
    }
    i32 at(u32 num, u32 frequency) const {
        if (exact) return ratio(num, frequency);
        return held_at(num);
    }
    // at() while the frequency holds across the chunk, which is never exact.
    i32 held_at(u32 num) const {
        const i32 t = over(num, r);
        return t >= kOne30 ? kOne31 : t * 2;
    }
};

// stmlib's polyBLEP residuals for an edge at t in Q31 (0..1 of a sample),
// returned in Q31: the step's correction to this sample and the next.
inline i32 this_blep(i32 t) { return mul(t, t) >> 1; }
inline i32 next_blep(i32 t) {
    const i32 u = kOne31 - t;
    return -(mul(u, u) >> 1);
}
inline i32 next_integrated_blep(i32 t) {
    const i32 t1 = t >> 1;
    const i32 t2 = mul(t1, t1);
    const i32 t4 = mul(t2, t2);
    return 402653184 - t1 + t2 + (t2 >> 1) - t4;  // 0.1875 - t/2 + 1.5 (t/2)^2 - (t/2)^4
}
inline i32 this_integrated_blep(i32 t) { return next_integrated_blep(kOne31 - t); }

// A frequency ratio of 2^(semitones / 12): a Q31 mantissa and an octave shift.
struct Transposition {
    i32 mantissa;  // 2^fraction / 2 in Q31
    i32 shift;     // octaves + 1
};

// semitones in Q16, within +-127 semitones; exact to about 1e-9 (Plaits'
// SemitonesToRatio steps by 1/256 semitone).
inline Transposition transposition(i32 semitones) {
    const i32 octaves = mul(semitones * 256, 178956971);  // / 12, Q24
    const u32 fraction = static_cast<u32>(octaves) & 0xffffffu;
    const u32 fine = (fraction >> 8) & 0xffu, weight = fraction & 0xffu;
    const i32 low = kExp2Fine[fine], high = kExp2Fine[fine + 1];
    const i32 fine_ratio = low + static_cast<i32>((static_cast<u32>(high - low) * weight) >> 8);
    Transposition t;
    t.mantissa = mul(kExp2[fraction >> 16], fine_ratio) * 2;  // Q30 product, below 2^31
    t.shift = (octaves >> 24) + 1;
    return t;
}

// f * ratio, saturating at Plaits' maximum frequency.
// f * ratio, saturating at limit (Plaits' maximum frequency unless given).
inline u32 transpose(u32 f, const Transposition& t, u32 limit = kMaxFrequency) {
    if (f > kMaxFrequency) f = kMaxFrequency;
    const u32 scaled = static_cast<u32>(mul(static_cast<i32>(f), t.mantissa));  // f * 2^fraction / 2
    if (t.shift <= 0) return t.shift <= -31 ? 0 : scaled >> -t.shift;
    if (t.shift >= 31 || scaled > (limit >> t.shift)) return limit;
    return scaled << t.shift;
}

// A440 at 44.1 kHz, the reference for Plaits' absolute pitches, and Plaits'
// a0, (440 / 8) Hz, where its engines start.
const u32 kA4 = 42852281u;
const u32 kA0 = 5356535u;

// The MIDI note of a frequency at 44.1 kHz, Q16 (Plaits' note), to about
// a thousandth of a semitone.
inline i32 midi_note(u32 frequency) {
    if (frequency == 0) frequency = 1;
    const u32 shift = static_cast<u32>(clz32(frequency));
    const u32 normal = frequency << shift;  // 2^31..2^32 - 1
    const u32 index = (normal >> 26) & 31u, weight = (normal >> 10) & 0xffffu;
    const i32 a = kLog2[index], b = kLog2[index + 1];
    const i32 log2 = (static_cast<i32>(31 - shift) << 16) + a + static_cast<i32>((static_cast<u32>(b - a) * weight) >> 16);
    return 69 * 65536 + (log2 - 1661526) * 12;  // log2(kA4) = 25.3528 in Q16
}

// stmlib's Random: the linear congruential generator Plaits draws its noise
// from (one global state there; one per engine here), from stmlib's seed.
struct Random {
    u32 state;
    void init() { state = 0x21; }
    u32 word() { return state = state * 1664525u + 1013904223u; }  // GetWord; GetFloat is word / 2^32
    i16 sample() { return static_cast<i16>(word() >> 16); }        // GetSample
};

// stmlib::ParameterInterpolator over a 16-sample chunk: a linear ramp from the
// state's previous value to the new one; the state follows it.
const unsigned kChunk = 16;
const unsigned kChunkShift = 4;

// (target - state) / 16, truncating: a ramp never passes its target. Only a
// ramp across more than the whole range needs the difference's 33rd bit.
inline i32 chunk_step(i32 state, i32 target) {
    const i32 d = static_cast<i32>(static_cast<u32>(target) - static_cast<u32>(state));
    if (((target ^ state) & (target ^ d)) < 0) return static_cast<i32>((static_cast<i64>(target) - state) / static_cast<i64>(kChunk));
    return (d + ((d >> 31) & static_cast<i32>(kChunk - 1))) >> kChunkShift;
}

struct Ramp {
    i32 value, step;
    Ramp(i32 state, i32 target) : value(state), step(chunk_step(state, target)) {}
    i32 next() { return value += step; }
};
// A Ramp whose state is already its target: a value that holds.
struct Held {
    i32 value;
    explicit Held(i32 v) : value(v) {}
    i32 next() const { return value; }
};

// A value moving to a new target over a block's four chunks, a quarter of the
// way each; Plaits interpolates its pulse widths per sample instead.
const unsigned kChunks = 4;

struct BlockRamp {
    i32 from, to;  // Q31
    i32 at(unsigned chunk) const { return from + (to - from) / static_cast<i32>(kChunks) * static_cast<i32>(chunk + 1); }
    // The last chunk lands on the target exactly.
    i32 value(unsigned chunk) const { return chunk + 1 == kChunks ? to : at(chunk); }
    u32 pulse_width(unsigned chunk) const { return static_cast<u32>(value(chunk)) << 1; }
    void retarget(i32 target, bool jump) {
        from = jump ? target : to;
        to = target;
    }
};

// A Q30 table sample in Q15 or Q14 with a Q16 linear interpolation weight.
inline i32 lerp15(const i16* table, u32 index, u32 weight) {
    const i32 a = table[index], b = table[index + 1];
    return a * 32768 + mul((b - a) * 32768, static_cast<i32>(weight << 15));
}
inline i32 lerp14(const i16* table, u32 index, u32 weight) {
    const i32 a = table[index], b = table[index + 1];
    return a * 65536 + mul((b - a) * 65536, static_cast<i32>(weight << 15));
}

// Plaits' Sine(phase) of a Q32 phase, Q30: its table, linearly interpolated.
inline i32 sine(u32 phase) {
    const u32 index = phase >> 23;
    const i32 a = kSine[index], b = kSine[index + 1];
    return a + mul(b - a, static_cast<i32>(((phase >> 7) & 0xffffu) << 15));
}

// Plaits' SinePM: the sine a phase modulation of pm cycles (Q29, within +-4)
// away, Q30.
inline i32 sine_pm(u32 phase, i32 pm) { return sine(phase + static_cast<u32>(pm) * 8u); }
}  // namespace weave
