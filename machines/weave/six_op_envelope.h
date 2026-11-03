#pragma once
// Plaits' fm::Envelope (plaits/dsp/fm/envelope.h), the DX7's four-segment
// envelope as fm::OperatorEnvelope and fm::PitchEnvelope run it, in fixed
// point. Their levels and per-sample increments come from a patch
// (tools/tables_six_op.py); Plaits' envelope scrubbing (RenderAtSample, for
// an unpatched trigger) is not used.
#include "six_op_units.h"

namespace weave {
namespace six_op {
// An increment a sample from the tables (a float32's mantissa m and a shift
// s, m / 2^s) times a render's rate: its phase increment, Q31, held at 1.0.
inline u32 phase_increment(u32 word, const Scale& rate) {
    const u32 m = word & 0xffffffu;
    if (!m) return 0;
    const u32 product = static_cast<u32>(mul(static_cast<i32>(m << 7), rate.mantissa));  // 1..8, Q28
    const i32 shift = static_cast<i32>(word >> 24) - 26 - rate.exponent;
    if (shift >= 32) return 0;
    if (shift >= 0) return product >> shift;
    return -shift >= 3 || product >= (kPhaseOne >> -shift) ? kPhaseOne : product << -shift;
}

// Levels in Q24: TL / 8 for an operator (its amplitude is 2^(level - 14)),
// octaves for the pitch. Reshaped, ascending segments start no lower than
// 6.7 and bend, as the DX7's do.
template <bool kReshape>
struct Envelope {
    u32 phase;  // the segment's, Q31
    i32 start;  // where the segment starts: the previous level, or where a gate change left it
    u32 stage;  // 0..2 while the gate is high, 3 after it falls

    void init() {
        stage = 3;
        phase = kPhaseOne;
        start = 0;
    }

    // One render's step of size samples at rate = size * scaling (attack
    // and decay) or with release, Plaits' Render(gate, rate, ad_scale,
    // release_scale): the level at its end.
    i32 render(bool gate, const i32* level, const u32* increment, const Scale& attack, const Scale& release) {
        if (gate ? stage == 3 : stage != 3) {
            start = value(level);
            stage = gate ? 0 : 3;
            phase = 0;
        }
        const u32 step = phase_increment(increment[stage], stage == 3 ? release : attack);
        if (step >= kPhaseOne - phase) {
            if (stage >= 2) {
                phase = kPhaseOne;
            } else {
                phase = 0;
                ++stage;
            }
            start = level[(stage + 3) & 3];  // Plaits' PREVIOUS_LEVEL
        } else {
            phase += step;
        }
        return value(level);
    }

    i32 value(const i32* level) const {
        i32 from = start, to = level[stage];
        i32 p = static_cast<i32>(phase >> 1);  // Q30
        if (kReshape && from < to) {
            from = maximum(from, kFloor);
            to = maximum(to, kFloor);
            // p (2.5 - p) * 0.666667, the DX7's curved attack (1.0000005 at its end).
            const i32 bent = mul(p, 1342177280 - (p >> 1));  // Q28
            p = mul(bent << 2, 1431656448);                   // Q30
        }
        return from + mul((to - from) * 2, p);
    }

 private:
    static const i32 kFloor = 112407344;  // 6.7f, Q24
};
}  // namespace six_op
}  // namespace weave
