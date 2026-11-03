#pragma once
// Plaits' FMEngine (plaits/dsp/engine/fm_engine.cc), in fixed point.
#include "engines.h"

namespace weave {
// Two sine operators with feedback, 4x oversampled. HARMONICS: the
// modulator's ratio, quantized to musical steps from -12 to +36 semitones.
// TIMBRE: the index. MORPH: feedback, on the modulator's frequency below the
// middle and on its phase above. AUX: a sub-oscillator an octave down, phase
// modulated by the carrier.
class FmEngine {
 public:
    void init() {
        carrier_phase_ = 0;
        modulator_phase_ = 0;
        sub_phase_ = 0;
        carrier_frequency_ = kA0;
        modulator_frequency_ = kA0 >> 1;
        amount_ = 0;
        feedback_ = 0;
        previous_ = 0;
        for (unsigned j = 0; j < kOversampling; ++j) carrier_history_[j] = sub_history_[j] = 0;
    }

    void prepare(const Controls& c, u32 f0) {
        // Interpolate(lut_fm_frequency_quantizer, harmonics, 128).
        const u32 h = static_cast<u32>(c.harmonics), index = h >> 24;
        const i32 a = kFmRatio[index], b = kFmRatio[index + 1];
        const i32 ratio = a + mul(b - a, static_cast<i32>(((h >> 8) & 0xffffu) << 15));
        modulator_ = transposition(ratio - 24 * 65536);
        // Fewer partials for high modulators: 1 - (note - 72) * 0.025, squared.
        const i32 modulator_note = midi_note(f0) - 24 * 65536 + ratio;
        const u32 taming = static_cast<u32>(clamp(65536 - (modulator_note - 72 * 65536) / 40, 0, 65535));
        const i32 tame = static_cast<i32>((taming * taming) >> 1);  // Q31
        amount_target_ = mul(mul(c.timbre, c.timbre), tame);         // 2 timbre^2 taming, Q30
        feedback_target_ = (c.morph - kOne30) * 2;                    // 2 morph - 1, Q31
    }

    // OUT is the carrier; AUX, the sub-oscillator, is skipped when not heard.
    void render(unsigned, u32 f0, i32* out, i32* aux, bool, bool want_aux) {
        // 4x oversampling: note - 24 semitones per oversampled sample.
        const u32 carrier = (f0 > kMaxFrequency ? kMaxFrequency : f0) >> 2;
        const u32 modulator = transpose(f0, modulator_, 1u << 31);
        Ramp carrier_frequency(static_cast<i32>(carrier_frequency_), static_cast<i32>(carrier));
        Ramp modulator_frequency(static_cast<i32>(modulator_frequency_), static_cast<i32>(modulator >> 1));
        Ramp amount(amount_, amount_target_), feedback(feedback_, feedback_target_);
        // The low-passed carrier only feeds the feedback: it rests while there is none.
        const bool feeding = feedback_ != 0 || feedback_target_ != 0;
        for (unsigned i = 0; i < kChunk; ++i) {
            const i32 index = amount.next(), fb = feedback.next();
            const i32 fb2 = mul(fb, fb);
            const i32 phase_feedback = fb < 0 ? fb2 >> 1 : 0;      // 0.5 fb^2, Q31
            const i32 modulator_feedback = fb > 0 ? fb2 >> 2 : 0;  // 0.25 fb^2, Q31
            const u32 carrier_increment = static_cast<u32>(carrier_frequency.next());
            const i32 half = modulator_frequency.next();  // the modulator's increment / 2
            i32 carriers[kOversampling], subs[kOversampling];
            for (unsigned j = 0; j < kOversampling; ++j) {
                // Without feedback (morph at the middle) both feedback terms are zero: skip them.
                const i32 swing = phase_feedback ? mul(half, mul(previous_, phase_feedback) * 2) : 0;  // f * previous * feedback / 2
                modulator_phase_ += (static_cast<u32>(half) + static_cast<u32>(swing)) * 2u;
                carrier_phase_ += carrier_increment;
                sub_phase_ += carrier_increment >> 1;
                const i32 modulator_out = modulator_feedback ? sine_pm(modulator_phase_, mul(modulator_feedback, previous_) >> 1)
                                                             : sine(modulator_phase_);
                const i32 carrier_out = sine_pm(carrier_phase_, mul(index, modulator_out));
                if (feeding) previous_ += mul(carrier_out - previous_, kFeedbackPole);
                carriers[j] = carrier_out >> 1;
                if (want_aux) subs[j] = sine_pm(sub_phase_, mul(index, carrier_out) >> 2) >> 1;
            }
            // Plaits' 4x downsampler, an 8-tap FIR over this sample's four and
            // the previous four; its taps are symmetric, so pairs share one.
            i32 o = 0, a = 0;
            for (unsigned j = 0; j < kOversampling; ++j) {
                o += mul(carrier_history_[j] + carriers[3 - j], kFir4x[j]);
                carrier_history_[j] = carriers[j];
                if (want_aux) {
                    a += mul(sub_history_[j] + subs[3 - j], kFir4x[j]);
                    sub_history_[j] = subs[j];
                }
            }
            out[i] = o;
            aux[i] = a;
        }
        carrier_frequency_ = static_cast<u32>(carrier_frequency.value);
        modulator_frequency_ = static_cast<u32>(modulator_frequency.value);
        amount_ = amount.value;
        feedback_ = feedback.value;
    }

 private:
    static const unsigned kOversampling = 4;
    static const u32 kA0 = 5356535u;               // Plaits' a0 at 44.1 kHz, (440 / 8) / 44100 cycles per sample
    static const i32 kFeedbackPole = 107374182;    // ONE_POLE coefficient 0.05, Q31

    u32 carrier_phase_, modulator_phase_, sub_phase_;
    u32 carrier_frequency_, modulator_frequency_;  // the modulator's / 2
    i32 amount_, feedback_;
    i32 previous_;                                 // the carrier, low-passed, Q30
    i32 carrier_history_[4], sub_history_[4];      // the last sample's four oversampled values, Q29
    // Per block.
    Transposition modulator_;
    i32 amount_target_, feedback_target_;
};
}  // namespace weave
