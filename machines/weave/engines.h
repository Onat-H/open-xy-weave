#pragma once
// Plaits' synthesis engines (plaits/dsp/engine), in fixed point. Each
// prepares its controls once per 64-sample block, from the block's first
// pitch, then renders four 16-sample chunks to OUT and AUX, Q29. An output
// the voice does not hear (Aux at either end) is skipped where the other
// does not depend on it, and written as silence.
#include "oscillators.h"

namespace weave {
// Plaits' TRIG states (EngineParameters::trigger). Each Weave voice is one
// note with its trigger patched: the note's first block rises, every block
// while it sounds is high. Plaits' unpatched modes are not used.
const u32 kTriggerRisingEdge = 1, kTriggerUnpatched = 2, kTriggerHigh = 4;

// Plaits' HARMONICS, TIMBRE and MORPH, Q31; its trigger state for the block
// and its accent (0.8 without a LEVEL input, as on the OP-XY), Q31.
struct Controls {
    i32 harmonics, timbre, morph;
    u32 trigger;
    i32 accent;
    u32 rate_shift;  // 1 at Eco: the engine runs at 22.05 kHz, f0 doubled; 0 otherwise
};
const i32 kAccent = 1717986918;  // 0.8

// What a block's setup reads, to skip it while nothing it reads has moved.
struct HeldControls {
    i32 harmonics, timbre, morph, accent;
    u32 f0;

    void init() { harmonics = -1; }  // a control is never negative
    bool same(const Controls& c, u32 f) {
        if (c.harmonics == harmonics && c.timbre == timbre && c.morph == morph && c.accent == accent && f == f0) return true;
        harmonics = c.harmonics;
        timbre = c.timbre;
        morph = c.morph;
        accent = c.accent;
        f0 = f;
        return false;
    }
};

// Plaits 1.2's VirtualAnalogEngine (VA_VARIANT 2), "pair of classic waveforms".
// OUT: a variable square (TIMBRE: width, then sync) plus a variable saw
// (MORPH: notch, triangle, saw) detuned by HARMONICS. AUX: two hard-synced
// variable waveshapes (MORPH), swept by TIMBRE.
class VirtualAnalogEngine {
 public:
    void init() {
        primary_.init();
        auxiliary_.init();
        auxiliary_.set_master_phase(0x40000000u);  // 0.25
        sync_.init();
        variable_saw_.init();
        square_gain_ = 0;
        saw_gain_ = 0;
        primed_ = false;
    }

    void prepare(const Controls& c) {
        const i32 sync_amount = mul(c.timbre, c.timbre);
        const i32 detune = detuning(c.harmonics);
        const i32 sync_semitones = mul(sync_amount, 48 << 16);
        auxiliary_detune_ = transposition(detune);
        primary_sync_ = transposition(sync_semitones);
        auxiliary_sync_ = transposition(detune + sync_semitones);

        shape_ = c.morph > 1431655765 ? kOne31 : c.morph + (c.morph >> 1);  // min(1.5 morph, 1)
        // 0.5 + (morph - 0.66) * 1.46, within 0.5..0.995.
        const i32 pw = kOne30 + mul(c.morph - 1417339208, 1567663063) * 2;
        pw_.retarget(clamp(pw, kOne30, 2136746230), !primed_);

        // Square: width 1.3 timbre - 0.15 within 0.005..0.5, then synced
        // (timbre - 0.5)^2 * 192 semitones up.
        const i32 square_pw = clamp(mul(c.timbre, 1395864371) - 161061274, 5368709, kOne29);  // Q30
        square_pw_.retarget(square_pw << 1, !primed_);
        const i32 above_half = c.timbre - kOne30;
        square_sync_ = transposition(above_half > 0 ? mul(mul(above_half, above_half), 192 << 16) : 0);
        const i32 square_gain = c.timbre >= 268435456 ? kOne31 : c.timbre << 3;  // min(8 timbre, 1)

        // Saw: width rises to 1 at morph 0.5 then falls, times 1.1, within 0.005..1.
        const i32 saw_base = c.morph < kOne30 ? c.morph + kOne30 : kOne31 - (c.morph - kOne30) * 2;
        const i32 saw_pw = clamp(mul(saw_base, 1181116006), 5368709, kOne30);  // Q30
        saw_pw_.retarget(saw_pw >= kOne30 ? kOne31 : saw_pw << 1, !primed_);
        const i32 saw_from = 920350134;  // 9/21: 10 - 21 morph reaches 1 below it, 0 at 10/21
        saw_shape_ = c.morph <= saw_from ? kOne31
            : c.morph - saw_from >= 102261126 ? 0 : kOne31 - (c.morph - saw_from) * 21;
        const i32 rest = kOne31 - c.morph;
        const i32 saw_gain = maximum(rest >= 268435456 ? kOne31 : rest << 3, 42949673);  // 8 (1 - morph), 0.02..1

        // Gains normalised by the louder one: 0.3 square, 0.5 saw.
        const i32 square_norm = square_gain >= saw_gain ? kOne31 : ratio(static_cast<u32>(square_gain), static_cast<u32>(saw_gain));
        const i32 saw_norm = saw_gain >= square_gain ? kOne31 : ratio(static_cast<u32>(saw_gain), static_cast<u32>(square_gain));
        square_gain_target_ = mul(square_norm, 644245094);  // 0.3
        saw_gain_target_ = mul(saw_norm, kOne30);           // 0.5
        primed_ = true;
    }

    void render(unsigned chunk, u32 f0, i32* out, i32* aux, bool want_out, bool want_aux) {
        i32 temp[kChunk];
        const u32 primary_f = f0;
        const u32 auxiliary_f = transpose(f0, auxiliary_detune_);

        // Monster sync to AUX.
        if (want_aux) {
            const u32 pw = pw_.pulse_width(chunk);
            primary_.render(primary_f, transpose(f0, primary_sync_), pw, shape_, temp);
            auxiliary_.render(auxiliary_f, transpose(f0, auxiliary_sync_), pw, shape_, aux);
            for (unsigned i = 0; i < kChunk; ++i) aux[i] = (aux[i] - temp[i]) >> 1;
        } else {
            for (unsigned i = 0; i < kChunk; ++i) aux[i] = 0;
        }

        // Variable square and variable saw to OUT.
        if (!want_out) {
            for (unsigned i = 0; i < kChunk; ++i) out[i] = 0;
            return;
        }
        sync_.render(primary_f, transpose(f0, square_sync_), square_pw_.pulse_width(chunk), kOne31, temp);
        variable_saw_.render(auxiliary_f, saw_pw_.pulse_width(chunk), saw_shape_, out);
        Ramp square_gain(square_gain_, square_gain_target_), saw_gain(saw_gain_, saw_gain_target_);
        for (unsigned i = 0; i < kChunk; ++i) out[i] = mul(out[i], saw_gain.next()) + mul(square_gain.next(), temp[i]);
        square_gain_ = square_gain.value;
        saw_gain_ = saw_gain.value;
    }

    // Plaits' ComputeDetuning: HARMONICS through unison, fifth, octave,
    // octave + fifth and two octaves, either way; Q16 semitones.
    static i32 detuning(i32 harmonics) {
        static const i32 intervals[5] = {0, 459407, 787087, 1245839, 1573519};  // 0, 7.01, 12.01, 19.01, 24.01
        i32 detune = clamp(mul(harmonics, 1100585370) - 550292685, -kOne29, kOne29);  // 2.05 h - 1.025, Q29
        const bool negative = detune < 0;
        detune = mul(negative ? -detune : detune, 2147429960);  // * 3.9999 / 4: 0..4 in Q27
        const i32 integral = detune >> 27;
        const i32 fraction = (detune & ((1 << 27) - 1)) << 4;  // Q31
        const i32 a = intervals[integral], b = intervals[integral + 1];
        const i32 semitones = a + mul(b - a, squash(squash(fraction)));
        return negative ? -semitones : semitones;
    }
 private:
    // x^2 (3 - 2x), Q31.
    static i32 squash(i32 x) {
        const i32 y = mul(mul(x, x), 3 * kOne29 - (x >> 1));  // Q29
        return y >= kOne29 ? kOne31 : y << 2;
    }

    VariableShapeOscillator primary_, auxiliary_, sync_;
    VariableSawOscillator variable_saw_;
    i32 square_gain_, saw_gain_;
    bool primed_;
    // Per block.
    Transposition auxiliary_detune_, primary_sync_, auxiliary_sync_, square_sync_;
    BlockRamp pw_, square_pw_, saw_pw_;
    i32 shape_, saw_shape_, square_gain_target_, saw_gain_target_;
};

// Plaits' WaveshapingEngine: a slope (MORPH: its symmetry) through a
// waveshaper (HARMONICS: inverse tan to double bump) into a wavefolder
// (TIMBRE: its gain). AUX: a sine folded by a second, asymmetric folder.
class WaveshapingEngine {
 public:
    void init() {
        slope_.init();
        triangle_.init();
        shape_ = 0;
        wavefolder_gain_ = 0;
        overtone_gain_ = 0;
        primed_ = false;
    }

    void prepare(const Controls& c, u32 f0) {
        pw_.retarget(mul(c.morph, 966367642) + kOne30, !primed_);  // 0.5 + 0.45 morph
        // How rich the slope is, to tame the shaper and folder at high notes.
        const i32 slope = (3 << 16) + mul(absolute(c.morph - kOne30), 5 << 16);  // Q16: 3 + 5 |morph - 0.5|
        const i32 distance = absolute(c.harmonics - kOne30);
        const i32 shape_amount = distance >= kOne30 ? kOne31 : distance * 2;  // |harmonics - 0.5| 2
        const i32 shape_attenuation = tame(f0, slope, kTame16);
        const i32 folder_richness = (3 << 16) + mul(mul(shape_amount, shape_attenuation), 5 << 16);
        const i32 folder_attenuation = tame(f0, static_cast<i32>(wide(slope, folder_richness) >> 16), kTame12);
        shape_target_ = kOne30 + mul(c.harmonics - kOne30, shape_attenuation);
        wavefolder_gain_target_ = 64424509 + mul(mul(c.timbre, folder_attenuation), 987842478);  // 0.03 + 0.46 t a
        const i32 overtone = c.timbre + mul(c.timbre, kOne31 - c.timbre);  // t (2 - t)
        overtone_target_ = overtone + mul(overtone, kOne31 - overtone);
        primed_ = true;
    }

    // AUX folds OUT's shaped slope: only AUX can be skipped.
    void render(unsigned chunk, u32 f0, i32* out, i32* aux, bool, bool want_aux) {
        slope_.render(f0, pw_.pulse_width(chunk), out);
        if (want_aux) triangle_.render(f0, kHalfCycle, aux);
        Ramp shape(shape_, shape_target_), gain(wavefolder_gain_, wavefolder_gain_target_);
        Ramp overtone(overtone_gain_, overtone_target_);
        for (unsigned i = 0; i < kChunk; ++i) {
            const i32 s = mul(shape.next(), 2147429960);  // * 3.9999 / 4
            const opxy::i16* shape_1 = kWaveshapers[s >> 29];
            const opxy::i16* shape_2 = kWaveshapers[(s >> 29) + 1];
            const u32 shape_weight = static_cast<u32>(s >> 13) & 0xffffu;
            // 127 x + 128, Q16. Plaits wraps an overshoot past 1.0 to the
            // table's start, a full-scale click; the port holds the end.
            const i32 position = clamp(127 * (out[i] >> 13) + (128 << 16), 0, (256 << 16) - 1);
            const u32 index = static_cast<u32>(position) >> 16, weight = static_cast<u32>(position) & 0xffffu;
            const i32 x = lerp15(shape_1, index, weight), y = lerp15(shape_2, index, weight);
            const i32 mix = x + mul(y - x, static_cast<i32>(shape_weight << 15));
            const i32 fold_index = clamp(mul(mix, gain.next()) + kOne29, 0, kOne30 - 1);
            const u32 fi = static_cast<u32>(fold_index) >> 18, fw = (static_cast<u32>(fold_index) >> 2) & 0xffffu;
            out[i] = lerp14(kFold, fi, fw) >> 1;
            if (want_aux) {
                const i32 fold_2 = -lerp14(kFold2, fi, fw);
                const i32 sin = sine((static_cast<u32>(aux[i]) << 1) + kHalfCycle);  // Sine(aux / 4 + 0.5)
                aux[i] = (sin + mul(fold_2 - sin, overtone.next())) >> 1;
            } else {
                aux[i] = 0;
            }
        }
        shape_ = shape.value;
        wavefolder_gain_ = gain.value;
        overtone_gain_ = overtone.value;
    }

 private:
    // Plaits' Tame: how much of a control survives when f0 * harmonics
    // crowds Nyquist for an order; cubed. harmonics in Q16, result Q31.
    // scale is 1 / (0.5 - 0.5 / order) in Q16.
    static const i32 kTame16 = 139810;  // order 16: 32 / 15
    static const i32 kTame12 = 142988;  // order 12: 24 / 11
    static i32 tame(u32 f0, i32 harmonics, i32 scale) {
        const i32 f = static_cast<i32>(f0 > kMaxFrequency ? kMaxFrequency : f0);
        const i64 product = wide(f, harmonics) >> 16;  // f0 h, Q32
        if (product >= (static_cast<i64>(1) << 31)) return 0;
        // (0.5 - f0 h) * scale, Q31; f0 h is never negative.
        const i64 amount = static_cast<i64>(wide(static_cast<u32>((static_cast<i64>(1) << 31) - product), static_cast<u32>(scale)) >> 17);
        const i32 a = amount >= kOne31 ? kOne31 : static_cast<i32>(amount);
        return mul(mul(a, a), a);
    }

    SlopeOscillator slope_, triangle_;
    i32 shape_, wavefolder_gain_, overtone_gain_;
    bool primed_;
    // Per block.
    BlockRamp pw_;
    i32 shape_target_, wavefolder_gain_target_, overtone_target_;
};
}  // namespace weave
