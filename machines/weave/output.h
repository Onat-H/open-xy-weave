#pragma once
// Plaits' output stage, shared by the voice (engine.cpp) and the screen
// (display.cpp), which shows what Aux lets you hear.
#include "core.h"

namespace weave {
// Plaits' post-processing gains per model (Voice::Init's RegisterInstance),
// Q29. A negative gain runs the output through stmlib's Limiter at that
// pre-gain instead.
const i32 kOutGain[kModels] = {
    429496730, 375809638, 322122547, 375809638, 429496730, 322122547, 429496730, -375809638,     // 0.8 0.7 0.6 0.7 0.8 0.6 0.8 -0.7
    -1610612736, -536870912, -1073741824, -536870912, -536870912, 429496730, 429496730, 429496730,  // -3 -1 -2 -1 -1 0.8 0.8 0.8
    536870912, 375809638, 536870912, 536870912, 536870912, 375809638, 429496730, 268435456};    // 1 0.7 1 1 1 0.7 0.8 0.5
const i32 kAuxGain[kModels] = {
    429496730, 322122547, 322122547, 322122547, 429496730, 322122547, 429496730, 429496730,      // 0.8 0.6 0.6 0.6 0.8 0.6 0.8 0.8
    536870912, -536870912, 536870912, 429496730, 429496730, 429496730, 429496730, 429496730,     // 1 -1 1 0.8 0.8 0.8 0.8 0.8
    536870912, 375809638, 536870912, 536870912, 536870912, 375809638, 429496730, 268435456};    // 1 0.7 1 1 1 0.7 0.8 0.5
// One output's samples after Plaits' ChannelPostProcessor, clipped as its
// codec clips: the limiter for a negative gain, else the gain, whose clip at
// +-1 is already its range.
template <unsigned kSpan>
inline void post(Limiter& limiter, const i32* in, i32 gain, i32* out) {
    if (gain < 0) {
        Limiter held = limiter;  // in registers for the span
        for (unsigned i = 0; i < kSpan; ++i) out[i] = clamp(held.process(in[i], -gain), -kOne29, kOne29);
        limiter = held;
    } else {
        for (unsigned i = 0; i < kSpan; ++i) out[i] = clamp(mul(in[i], gain), -(1 << 27), 1 << 27) * 4;
    }
}

}  // namespace weave
