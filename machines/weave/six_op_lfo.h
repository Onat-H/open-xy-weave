#pragma once
// Plaits' fm::Lfo (plaits/dsp/fm/lfo.h), the DX7's LFO with its delay, in
// fixed point. Its rate, delay and depths come from the patch
// (tools/tables_six_op.py); it steps once per 16-sample render, as Plaits'
// SixOpEngine steps it. Scrub (an unpatched trigger) is not used.
#include "six_op_units.h"

namespace weave {
namespace six_op {
class Lfo {
 public:
    enum Waveform { kTriangle, kRampDown, kRampUp, kSquare, kSine, kSampleHold };

    void init() {
        phase_ = 0;
        delay_ = 0;
        value_ = 0;
        held_ = 0;
        random_.init();
    }

    // At a note's trigger: the phase restarts if the patch syncs it, the delay always.
    void reset(u32 patch) {
        if (kSixOpPatch[patch] & (1u << 12)) phase_ = 0;
        delay_ = 0;
    }

    // Plaits' Step(16): a new random value at each wrap, then the waveform's
    // value, then the delay ramp (faster in its first half).
    void step(u32 patch) {
        const u32 next = phase_ + kSixOpLfoRate[patch];
        if (next < phase_) held_ = static_cast<i32>(random_.word() >> 2);  // GetFloat, Q30
        phase_ = next;
        switch ((kSixOpPatch[patch] >> 9) & 7u) {
            case kTriangle: value_ = static_cast<i32>((phase_ < kHalfCycle ? kHalfCycle - phase_ : phase_ - kHalfCycle) >> 1); break;
            case kRampDown: value_ = kOne30 - static_cast<i32>(phase_ >> 2); break;
            case kRampUp: value_ = static_cast<i32>(phase_ >> 2); break;
            case kSquare: value_ = phase_ < kHalfCycle ? 0 : kOne30; break;
            case kSine: value_ = kOne29 + (sine(phase_ + kHalfCycle) >> 1); break;
            default: value_ = held_; break;
        }
        const u32 increment = kSixOpLfoDelay[patch * 2 + (delay_ < (kPhaseOne >> 1) ? 0 : 1)];
        delay_ = increment >= kPhaseOne - delay_ ? kPhaseOne : delay_ + increment;
    }

    // (value - 0.5) * delay ramp * pitch depth, octaves, Q24.
    i32 pitch_mod(u32 patch) const {
        return mul(mul(value_ - kOne29, ramp()), kSixOpLfoDepth[patch * 2 + 1]) >> 3;
    }
    // (1 - value) * delay ramp * amplitude depth, Q30.
    i32 amp_mod(u32 patch) const {
        return mul(mul(kOne30 - value_, ramp()), kSixOpLfoDepth[patch * 2]) * 2;
    }

 private:
    // 0 for the delay's first half, then rising to 1, Q30.
    i32 ramp() const { return delay_ < (kPhaseOne >> 1) ? 0 : static_cast<i32>(delay_ - (kPhaseOne >> 1)); }

    u32 phase_;   // Q32
    u32 delay_;   // Q31, 0..1
    i32 value_;   // the waveform at the last step, Q30
    i32 held_;    // sample and hold, Q30
    Random random_;
};
}  // namespace six_op
}  // namespace weave
