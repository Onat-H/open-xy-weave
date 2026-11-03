// Weave: Mutable Instruments Plaits' engines, by Emilie Gillet, rebuilt in
// fixed point for the OP-XY (vendor/LICENSE). Each voice is one Plaits voice
// without its low-pass gate: the OP-XY's envelope, filter and level follow.
#include "core.h"

namespace weave {
// Plaits scales each model's OUT and AUX (Voice::Init's RegisterInstance).
const i32 kOutGain[kModels] = {1717986918, 1503238554};  // 0.8, 0.7
const i32 kAuxGain[kModels] = {1717986918, 1288490189};  // 0.8, 0.6
// Plaits' full-scale int16 output (1.0, Q30) to Q31: Macro Osc's level, 6.8 dB
// below half scale, so stock volume readouts sound alike. outputPeakQ31 in
// definition.json is 2^30 times this, 488,570,880.
const i32 kOutputLevel = 977141760;

inline u32 model_from(i32 q31) {
    const u32 model = (static_cast<u32>(unipolar(q31)) >> 16) * kModels >> 15;
    return model < kModels ? model : kModels - 1;
}

inline void restart(Voice& voice) {
    if (voice.model == kVirtualAnalog) voice.virtual_analog.init();
    else voice.waveshaping.init();
}

// Callbacks run serially per voice; owner is a stable nonzero voice ID.
inline void initialize(Voice& voice, Shared&, u32) {
    voice.model = kVirtualAnalog;
    restart(voice);
}
inline void start(Voice& voice, Shared&, u32) { restart(voice); }
inline void destroy(Voice&, Shared&, u32) {}

inline void render(Voice& voice, Shared&, u32, opxy::Output output,
                   opxy::Parameters parameters, opxy::Pitch pitch) {
    const u32 model = model_from(parameters[0]);
    if (model != voice.model) {
        voice.model = model;
        restart(voice);
    }
    const Controls controls = {unipolar(parameters[1]), unipolar(parameters[2]), unipolar(parameters[3])};
    const i32 aux_mix = unipolar(parameters[4]);
    if (model == kVirtualAnalog) voice.virtual_analog.prepare(controls);
    else voice.waveshaping.prepare(controls, pitch[0]);

    const bool want_out = aux_mix < kOne31, want_aux = aux_mix > 0;
    for (unsigned chunk = 0; chunk < kChunks; ++chunk) {
        i32 out[kChunk], aux[kChunk];
        const u32 f0 = pitch[chunk * kChunk];
        if (model == kVirtualAnalog) voice.virtual_analog.render(chunk, f0, out, aux, want_out, want_aux);
        else voice.waveshaping.render(chunk, f0, out, aux, want_out, want_aux);
        for (unsigned i = 0; i < kChunk; ++i) {
            // Each output clipped as Plaits' codec clips it, then OUT crossfades to AUX.
            const i32 o = clamp(mul(out[i], kOutGain[model]), -kOne29, kOne29);
            const i32 a = clamp(mul(aux[i], kAuxGain[model]), -kOne29, kOne29);
            output[chunk * kChunk + i] = mul((o + mul(a - o, aux_mix)) * 2, kOutputLevel);
        }
    }
}
}
