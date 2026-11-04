// Weave: Mutable Instruments Plaits' engines, by Emilie Gillet, rebuilt in
// fixed point for the OP-XY (vendor/LICENSE). Each voice is one Plaits voice
// without its low-pass gate: the OP-XY's envelope, filter and level follow.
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
// Plaits' full-scale int16 output (1.0, Q30) to Q31: Macro Osc's level, 6.8 dB
// below half scale, so stock volume readouts sound alike. outputPeakQ31 in
// definition.json is 2^30 times this, 488,570,880.
const i32 kOutputLevel = 977141760;

// One output after Plaits' ChannelPostProcessor, clipped as its codec clips.
inline i32 post(Limiter& limiter, i32 x, i32 gain) {
    const i32 y = gain < 0 ? limiter.process(x, -gain) : clamp(mul(x, gain), -(1 << 27), 1 << 27) * 4;
    return clamp(y, -kOne29, kOne29);
}

inline void restart(Voice& voice) {
    engine_init(voice.engine, voice.model);
    voice.limiter[0].init();
    voice.limiter[1].init();
}

// Callbacks run serially per voice; owner is a stable nonzero voice ID.
inline void initialize(Voice& voice, Shared& shared, u32) {
    if (!shared.primed) {
        shared.arpeggiator.init();
        shared.random.init();
        shared.primed = true;
    }
    voice.model = kVirtualAnalog;
    voice.fresh = true;
    restart(voice);
}
inline void start(Voice& voice, Shared&, u32) {
    voice.fresh = true;
    restart(voice);
}
inline void destroy(Voice&, Shared&, u32) {}

inline void render(Voice& voice, Shared& shared, u32, opxy::Output output,
                   opxy::Parameters parameters, opxy::Pitch pitch) {
    const u32 model = model_from(parameters[0]);
    if (model != voice.model) {
        voice.model = model;
        restart(voice);
    }
    const Controls controls = {unipolar(parameters[1]), unipolar(parameters[2]), unipolar(parameters[3]),
                               voice.fresh ? kTriggerRisingEdge | kTriggerHigh : kTriggerHigh, kAccent};
    // A chiptune note steps the track's arpeggio (Shared) at its first block.
    const bool arpeggio = voice.fresh && model == kChiptune;
    if (arpeggio) voice.engine.chiptune.resume(shared.arpeggiator, shared.random);
    voice.fresh = false;
    const i32 aux_mix = unipolar(parameters[4]);
    engine_prepare(voice.engine, model, controls, pitch[0]);

    const bool want_out = aux_mix < kOne31, want_aux = aux_mix > 0;
    const i32 out_gain = kOutGain[model], aux_gain = kAuxGain[model];
    for (unsigned chunk = 0; chunk < kChunks; ++chunk) {
        i32 out[kChunk], aux[kChunk];
        engine_render(voice.engine, model, chunk, pitch[chunk * kChunk], out, aux, want_out, want_aux);
        // Each output post-processed as Plaits does, then OUT crossfades to AUX;
        // at either end of Aux the other output is not rendered or post-processed.
        i32* const to = output + chunk * kChunk;
        if (!want_aux) {
            for (unsigned i = 0; i < kChunk; ++i) to[i] = mul(post(voice.limiter[0], out[i], out_gain) * 2, kOutputLevel);
        } else if (!want_out) {
            for (unsigned i = 0; i < kChunk; ++i) to[i] = mul(post(voice.limiter[1], aux[i], aux_gain) * 2, kOutputLevel);
        } else {
            for (unsigned i = 0; i < kChunk; ++i) {
                const i32 o = post(voice.limiter[0], out[i], out_gain);
                const i32 a = post(voice.limiter[1], aux[i], aux_gain);
                to[i] = mul((o + mul(a - o, aux_mix)) * 2, kOutputLevel);
            }
        }
    }
    if (arpeggio) voice.engine.chiptune.hand_back(shared.arpeggiator, shared.random);
}
}
