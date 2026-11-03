#pragma once
// Plaits' PhaseDistortionEngine (plaits/dsp/engine2/phase_distortion_engine.cc), "phase distortion", in fixed point.
#include "engines.h"
#include "vcfpd_shaper.h"

namespace weave {
// A sine at the note, 2x oversampled, its phase modulated by a band-limited
// asymmetric triangle. HARMONICS: the triangle's frequency, in FM's musical
// ratios from an octave below the note to three above. TIMBRE: the
// modulation depth, up to 8 cycles, less as the triangle rises in pitch.
// MORPH: the triangle's asymmetry, its peak moving from the middle to 99% of
// its cycle. OUT: phase distortion, the triangle restarted with every cycle
// of the sine and faded at its ends, the sine's own phase skewed with the
// asymmetry; AUX: phase modulation by the free-running triangle.
class PhaseDistortionEngine {
 public:
    static const bool kPorted = true;

    void init() {
        shaper_.init();
        modulator_.init();
        primed_ = false;
    }

    void prepare(const Controls& c, u32) {
        // Interpolate(lut_fm_frequency_quantizer, harmonics, 128), Q24 semitones.
        const u32 h = static_cast<u32>(c.harmonics), index = h >> 24;
        const i32 a = kPdRatio[index], b = kPdRatio[index + 1];
        ratio_ = vcfpd::transposition24(a + mul(b - a, static_cast<i32>((h & 0xffffffu) << 7)));
        pw_.retarget(kOne30 + mul(c.morph, 1052266988), !primed_);  // 0.5 + 0.49 morph, Q31
        amount_ = mul(c.timbre, c.timbre);                           // 8 timbre^2, Q28
        primed_ = true;
    }

    // OUT (synced) and AUX (free-running) are independent: either is
    // skipped when not heard.
    void render(unsigned chunk, u32 f0, i32* out, i32* aux, bool want_out, bool want_aux) {
        // 2x oversampled: the note's frequency halves.
        const u32 f = f0 >> 1;
        const u32 modulator = vcfpd::transpose_exact(f, ratio_);  // min(0.25, f ratio)
        // 8 timbre^2 (1 - 3.8 modulator), Q28.
        const i32 amount = mul(amount_, kOne31 - mul(static_cast<i32>(modulator), 2040109466) * 2);
        const u32 pw = pw_.pulse_width(chunk);
        u32 phase[vcfpd::kOversampled];
        if (want_out) {
            shaper_.render(f, modulator, pw, amount, phase);
            downsample(phase, out);
        } else {
            for (unsigned i = 0; i < kChunk; ++i) out[i] = 0;
        }
        if (want_aux) {
            modulator_.render(f, modulator, pw, amount, phase);
            downsample(phase, aux);
        } else {
            for (unsigned i = 0; i < kChunk; ++i) aux[i] = 0;
        }
    }

 private:
    // Plaits' naive 0.5x downsampling: the mean of two Sine(phase + 0.25), Q29.
    static void downsample(const u32* phase, i32* out) {
        for (unsigned i = 0; i < kChunk; ++i)
            out[i] = (sine(phase[2 * i] + (1u << 30)) + sine(phase[2 * i + 1] + (1u << 30))) >> 2;
    }

    vcfpd::PhaseShaper<true> shaper_;
    vcfpd::PhaseShaper<false> modulator_;
    bool primed_;
    // Per block.
    Transposition ratio_;
    BlockRamp pw_;
    i32 amount_;
};
}  // namespace weave
