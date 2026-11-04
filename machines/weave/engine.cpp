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

// Eco renders below 2.76 kHz (Q32 cycles at 44.1 kHz), where a model's
// highest frequency at half the rate holds the note; additive below 689 Hz,
// where its spectrum still lies mostly below the half rate's Nyquist.
inline u32 eco_below(u32 model) { return model == kAdditive ? 1u << 26 : 1u << 28; }

inline void restart(Voice& voice) {
    engine_init(voice.engine, voice.model);
    voice.limiter[0].init();
    voice.limiter[1].init();
    for (unsigned k = 0; k < 5; ++k) voice.history[0][k] = voice.history[1][k] = 0;
}

// A frequency as an engine at half the rate counts it: twice as high.
inline u32 at_rate(u32 f, u32 shift) { return shift && f > 0x7fffffffu ? 0xffffffffu : f << shift; }

// Half-rate samples to twice as many: each one, then the midpoint between it
// and the next by 6-point Lagrange interpolation, (3 -25 150 150 -25 3) / 256,
// whose images of a tone at 5 kHz lie 37 dB below it. history holds the last
// five inputs; the output is three samples late. Q29, held within +-2 (the
// gain and clip that follow keep +-1).
inline void upsample(i32* history, const i32* in, i32* out) {
    i32 p0 = history[0], p1 = history[1], p2 = history[2], p3 = history[3], p4 = history[4];
    for (unsigned n = 0; n < kChunk; ++n) {
        const i32 p5 = in[n];
        // Pair sums at half scale, Q28; the taps over 2, Q31.
        const i32 middle = mul((p2 >> 1) + (p3 >> 1), 1258291200) - mul((p1 >> 1) + (p4 >> 1), 209715200) +
                           mul((p0 >> 1) + (p5 >> 1), 25165824);
        out[2 * n] = p2;
        out[2 * n + 1] = clamp(middle, -(1 << 29), (1 << 29) - 1) * 2;
        p0 = p1;
        p1 = p2;
        p2 = p3;
        p3 = p4;
        p4 = p5;
    }
    history[0] = p0;
    history[1] = p1;
    history[2] = p2;
    history[3] = p3;
    history[4] = p4;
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
    voice.eco = false;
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
    // Eco takes effect from the next note, or when the model changes.
    const bool eco = unipolar(parameters[5]) >= kOne30 && halves(model) && pitch[0] < eco_below(model);
    if (model != voice.model) {
        voice.model = model;
        voice.eco = eco;
        restart(voice);
    }
    if (voice.fresh) voice.eco = eco;
    const Controls controls = {unipolar(parameters[1]), unipolar(parameters[2]), unipolar(parameters[3]),
                               voice.fresh ? kTriggerRisingEdge | kTriggerHigh : kTriggerHigh, kAccent,
                               voice.eco ? 1u : 0u};
    // A chiptune note steps the track's arpeggio (Shared) at its first block.
    const bool arpeggio = voice.fresh && model == kChiptune;
    if (arpeggio) voice.engine.chiptune.resume(shared.arpeggiator, shared.random);
    voice.fresh = false;
    const i32 aux_mix = unipolar(parameters[4]);
    const u32 shift = controls.rate_shift;
    engine_prepare(voice.engine, model, controls, at_rate(pitch[0], shift));

    const bool want_out = aux_mix < kOne31, want_aux = aux_mix > 0;
    const i32 out_gain = kOutGain[model], aux_gain = kAuxGain[model];
    // At Eco two chunks fill the block, numbered 0 and 3 so that a value
    // stepped across a block's chunks still lands on its target.
    const unsigned span = kChunk << shift;
    for (unsigned part = 0; part < (kChunks >> shift); ++part) {
        const unsigned chunk = shift ? part * 3 : part;
        i32 out[2 * kChunk], aux[2 * kChunk];
        i32* const o_at = shift ? out + kChunk : out;
        i32* const a_at = shift ? aux + kChunk : aux;
        engine_render(voice.engine, model, chunk, at_rate(pitch[part * span], shift), o_at, a_at, want_out, want_aux);
        // The half-rate samples sit in the buffers' second halves; the twice
        // as many written from the start never pass one still to be read.
        if (shift) {
            if (want_out) upsample(voice.history[0], o_at, out);
            if (want_aux) upsample(voice.history[1], a_at, aux);
        }
        // Each output post-processed as Plaits does, then OUT crossfades to AUX;
        // at either end of Aux the other output is not rendered or post-processed.
        i32* const to = output + part * span;
        if (!want_aux) {
            for (unsigned i = 0; i < span; ++i) to[i] = mul(post(voice.limiter[0], out[i], out_gain) * 2, kOutputLevel);
        } else if (!want_out) {
            for (unsigned i = 0; i < span; ++i) to[i] = mul(post(voice.limiter[1], aux[i], aux_gain) * 2, kOutputLevel);
        } else {
            for (unsigned i = 0; i < span; ++i) {
                const i32 o = post(voice.limiter[0], out[i], out_gain);
                const i32 a = post(voice.limiter[1], aux[i], aux_gain);
                to[i] = mul((o + mul(a - o, aux_mix)) * 2, kOutputLevel);
            }
        }
    }
    if (arpeggio) voice.engine.chiptune.hand_back(shared.arpeggiator, shared.random);
}
}
