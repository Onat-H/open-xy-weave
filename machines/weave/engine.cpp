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

// A chunk's OUT and AUX post-processed, then OUT crossfaded to AUX; at either
// end of Aux the other output is neither rendered nor post-processed.
template <unsigned kSpan>
inline void finish(Voice& voice, u32 model, const i32* out, const i32* aux, i32 aux_mix, i32* to) {
    const bool want_out = aux_mix < kOne31, want_aux = aux_mix > 0;
    // OUT alone at a plain gain, the usual case: one loop.
    const i32 gain = kOutGain[model];
    if (!want_aux && gain >= 0) {
        for (unsigned i = 0; i < kSpan; ++i) to[i] = mul(clamp(mul(out[i], gain), -(1 << 27), 1 << 27) * 8, kOutputLevel);
        return;
    }
    i32 o[kSpan], a[kSpan];
    if (want_out) post<kSpan>(voice.limiter[0], out, kOutGain[model], o);
    if (want_aux) post<kSpan>(voice.limiter[1], aux, kAuxGain[model], a);
    if (!want_aux) {
        for (unsigned i = 0; i < kSpan; ++i) to[i] = mul(o[i] * 2, kOutputLevel);
    } else if (!want_out) {
        for (unsigned i = 0; i < kSpan; ++i) to[i] = mul(a[i] * 2, kOutputLevel);
    } else {
        for (unsigned i = 0; i < kSpan; ++i) to[i] = mul((o[i] + mul(a[i] - o[i], aux_mix)) * 2, kOutputLevel);
    }
}

// Eco renders below 2.76 kHz (Q32 cycles at 44.1 kHz), where a model's
// highest frequency at half the rate holds the note. Others stop earlier, where
// their spectra still lie mostly below the half rate's Nyquist: below 1.38 kHz
// the string machine (its chords two octaves up), swarm (its grains up to four
// octaves up) and modal (its modes), below 689 Hz additive, below 345 Hz the
// string (with few samples a period, its interpolated delay would damp it more).
inline u32 eco_below(u32 model) {
    return model == kString ? 1u << 25 : model == kAdditive ? 1u << 26 : model == kStringMachine || model == kSwarm || model == kModal ? 1u << 27 : 1u << 28;
}

// A voice's large engine goes back to the pool, if it has one.
inline void give_back(Voice& voice, Shared& shared) {
    if (!voice.engine.large) return;
    shared.lent &= ~(1u << static_cast<u32>(voice.engine.large - shared.large));
    voice.engine.large = nullptr;
}

// The first free large engine. There are as many as voices, so one is free.
inline LargeEngines* borrow(Shared& shared) {
    unsigned k = 0;
    while (k + 1 < kLargeEngines && (shared.lent >> k) & 1u) ++k;
    shared.lent |= 1u << k;
    return &shared.large[k];
}

inline void restart(Voice& voice, Shared& shared) {
    if (!large_model(voice.model)) {
        give_back(voice, shared);
    } else if (!voice.engine.large) {
        voice.engine.large = borrow(shared);
    }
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
    voice.model = kModels;  // no engine yet: the first render starts its model's
    voice.fresh = true;
    voice.eco = false;
}
inline void start(Voice& voice, Shared& shared, u32) {
    voice.fresh = true;
    if (voice.model < kModels) restart(voice, shared);
}
inline void destroy(Voice& voice, Shared& shared, u32) { give_back(voice, shared); }

inline void render(Voice& voice, Shared& shared, u32, opxy::Output output,
                   opxy::Parameters parameters, opxy::Pitch pitch) {
    const u32 model = model_from(parameters[0]);
    // Eco takes effect from the next note, or when the model changes.
    const bool eco = unipolar(parameters[5]) >= kOne30 && halves(model) && pitch[0] < eco_below(model);
    if (model != voice.model) {
        voice.model = model;
        voice.eco = eco;
        restart(voice, shared);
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
    if (!shift) {
        for (unsigned chunk = 0; chunk < kChunks; ++chunk) {
            i32 out[kChunk], aux[kChunk];
            engine_render(voice.engine, model, chunk, pitch[chunk * kChunk], out, aux, want_out, want_aux);
            finish<kChunk>(voice, model, out, aux, aux_mix, output + chunk * kChunk);
        }
    } else {
        // At Eco two chunks fill the block, numbered 0 and 3 so that a value
        // stepped across a block's chunks still lands on its target. The
        // half-rate samples sit in the buffers' second halves; the twice as
        // many written from the start never pass one still to be read.
        for (unsigned part = 0; part < 2; ++part) {
            i32 out[2 * kChunk], aux[2 * kChunk];
            engine_render(voice.engine, model, part * 3, at_rate(pitch[part * 2 * kChunk], 1), out + kChunk, aux + kChunk,
                          want_out, want_aux);
            if (want_out) upsample(voice.history[0], out + kChunk, out);
            if (want_aux) upsample(voice.history[1], aux + kChunk, aux);
            finish<2 * kChunk>(voice, model, out, aux, aux_mix, output + part * 2 * kChunk);
        }
    }
    if (arpeggio) voice.engine.chiptune.hand_back(shared.arpeggiator, shared.random);
}
}
