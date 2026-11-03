// Weave: Mutable Instruments Plaits' engines, by Emilie Gillet, rebuilt in
// fixed point for the OP-XY (vendor/LICENSE). Each voice is one Plaits voice
// without its low-pass gate: the OP-XY's envelope, filter and level follow.
#include "core.h"

namespace weave {
// Plaits scales each model's OUT and AUX (Voice::Init's RegisterInstance).
const i32 kOutGain[kModels] = {1717986918, 1503238554, 1288490189, 1503238554};  // 0.8, 0.7, 0.6, 0.7
const i32 kAuxGain[kModels] = {1717986918, 1288490189, 1288490189, 1288490189};  // 0.8, 0.6, 0.6, 0.6
// Plaits' full-scale int16 output (1.0, Q30) to Q31: Macro Osc's level, 6.8 dB
// below half scale, so stock volume readouts sound alike. outputPeakQ31 in
// definition.json is 2^30 times this, 488,570,880.
const i32 kOutputLevel = 977141760;

// Callbacks run serially per voice; owner is a stable nonzero voice ID.
inline void initialize(Voice& voice, Shared&, u32) {
    voice.model = kVirtualAnalog;
    engine_init(voice.engine, voice.model);
}
inline void start(Voice& voice, Shared&, u32) { engine_init(voice.engine, voice.model); }
inline void destroy(Voice&, Shared&, u32) {}

inline void render(Voice& voice, Shared&, u32, opxy::Output output,
                   opxy::Parameters parameters, opxy::Pitch pitch) {
    const u32 model = model_from(parameters[0]);
    if (model != voice.model) {
        voice.model = model;
        engine_init(voice.engine, model);
    }
    const Controls controls = {unipolar(parameters[1]), unipolar(parameters[2]), unipolar(parameters[3])};
    const i32 aux_mix = unipolar(parameters[4]);
    engine_prepare(voice.engine, model, controls, pitch[0]);

    const bool want_out = aux_mix < kOne31, want_aux = aux_mix > 0;
    for (unsigned chunk = 0; chunk < kChunks; ++chunk) {
        i32 out[kChunk], aux[kChunk];
        engine_render(voice.engine, model, chunk, pitch[chunk * kChunk], out, aux, want_out, want_aux);
        for (unsigned i = 0; i < kChunk; ++i) {
            // Each output clipped as Plaits' codec clips it, then OUT crossfades to AUX.
            const i32 o = clamp(mul(out[i], kOutGain[model]), -kOne29, kOne29);
            const i32 a = clamp(mul(aux[i], kAuxGain[model]), -kOne29, kOne29);
            output[chunk * kChunk + i] = mul((o + mul(a - o, aux_mix)) * 2, kOutputLevel);
        }
    }
}
}
