#pragma once
// Plaits' FMEngine (plaits/dsp/engine/fm_engine.cc), in fixed point.
#include "engines.h"

namespace weave {
// Two sine operators with feedback, 4x oversampled. HARMONICS: the
// modulator's ratio, quantized to musical steps from -12 to +36 semitones.
// TIMBRE: the index. MORPH: feedback, on the modulator's frequency below the
// middle and on its phase above. AUX: a sub-oscillator an octave down, phase
// modulated by the carrier.
// While AUX is not heard, there is no feedback and the sidebands stay far
// below Nyquist, oversampling only filters the note: one sample each is
// computed instead, at the same moment, through three taps with the same
// roll-off. That takes about a quarter of the work and sounds the same.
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
        direct_ = false;
        direct_1_ = direct_2_ = 0;
        for (unsigned j = 0; j < kOversampling; ++j) carrier_history_[j] = sub_history_[j] = 0;
    }

    void prepare(const Controls& c, u32 f0) {
        // Interpolate(lut_fm_frequency_quantizer, harmonics, 128).
        const u32 h = static_cast<u32>(c.harmonics), index = h >> 24;
        const i32 a = kFmRatio[index], b = kFmRatio[index + 1];
        const i32 ratio = a + mul(b - a, static_cast<i32>(((h >> 8) & 0xffffu) << 15));
        modulator_ = transposition(ratio - 24 * 65536);
        // Fewer partials for high modulators: 1 - (note - 72) * 0.025, squared.
        const i32 modulator_note = midi_note(f0 >> c.rate_shift) - 24 * 65536 + ratio;  // the note, at either rate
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
        if (!want_aux && faint(feedback_) && faint(feedback_target_) &&
            f0 + (wide(modulator, sideband_order()) >> 25) < kDirectBelow) {  // the modulator runs at 4x
            if (!direct_) start_direct();
            for (unsigned i = 0; i < kChunk; ++i) {
                const u32 carrier_increment = static_cast<u32>(carrier_frequency.next());
                const u32 half = static_cast<u32>(modulator_frequency.next());
                const i32 index = amount.next();
                modulator_phase_ += half * 8u;
                carrier_phase_ += carrier_increment * 4u;
                sub_phase_ += (carrier_increment >> 1) * 4u;
                // Half a step on: the newest of the three taps, whose middle one
                // falls where the downsampler's centre does, 3.5 steps back.
                const i32 newest = carrier_at(carrier_phase_ + (carrier_increment >> 1), modulator_phase_ + half, index) >> 1;
                out[i] = direct_1_ + mul((direct_2_ >> 1) + (newest >> 1) - direct_1_, kRollOff);
                aux[i] = 0;
                direct_2_ = direct_1_;
                direct_1_ = newest;
            }
            carrier_frequency_ = static_cast<u32>(carrier_frequency.value);
            modulator_frequency_ = static_cast<u32>(modulator_frequency.value);
            amount_ = amount.value;
            feedback_ = feedback_target_;
            return;
        }
        if (direct_) end_direct();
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
    static const i32 kFeedbackPole = 107374182;    // ONE_POLE coefficient 0.05, Q31
    static const i32 kFaint = 1 << 20;             // feedback whose square, its strength, lies near -130 dB
    static bool faint(i32 feedback) { return feedback > -kFaint && feedback < kFaint; }
    static const u32 kDirectBelow = 1u << 30;      // the sidebands' reach without oversampling, 11 kHz
    static const i32 kRollOff = 391056772;         // the three taps' fit to the downsampler up to 11 kHz, Q31

    static i32 carrier_at(u32 carrier_phase, u32 modulator_phase, i32 index) {
        return sine_pm(carrier_phase, mul(index, sine(modulator_phase)));
    }
    // 2 pi index + 3 in Q27: Carson's rule with a margin, in modulators above the note.
    u32 sideband_order() const {
        return static_cast<u32>((3 << 27) + mul(maximum(amount_, amount_target_), 1686629713));
    }
    // The three taps' two older inputs, where the oversampled path left off.
    void start_direct() {
        const u32 carrier = carrier_frequency_, half = modulator_frequency_;
        direct_1_ = carrier_at(carrier_phase_ + (carrier >> 1), modulator_phase_ + half, amount_) >> 1;
        direct_2_ = carrier_at(carrier_phase_ - carrier * 3u - (carrier >> 1), modulator_phase_ - half * 7u, amount_) >> 1;
        direct_ = true;
    }
    // The downsampler's last four inputs, where the direct path left off.
    void end_direct() {
        const u32 carrier = carrier_frequency_, modulator = modulator_frequency_ * 2u;
        for (unsigned j = 0; j < kOversampling; ++j) {
            const u32 back = kOversampling - 1 - j;
            const i32 carrier_out = carrier_at(carrier_phase_ - back * carrier, modulator_phase_ - back * modulator, amount_);
            carrier_history_[j] = carrier_out >> 1;
            sub_history_[j] = sine_pm(sub_phase_ - back * (carrier >> 1), mul(amount_, carrier_out) >> 2) >> 1;
        }
        direct_ = false;
    }

    u32 carrier_phase_, modulator_phase_, sub_phase_;
    u32 carrier_frequency_, modulator_frequency_;  // the modulator's / 2
    i32 amount_, feedback_;
    i32 previous_;                                 // the carrier, low-passed, Q30
    i32 carrier_history_[4], sub_history_[4];      // the last sample's four oversampled values, Q29
    bool direct_;                                  // the last chunk was not oversampled
    i32 direct_1_, direct_2_;                      // its last two samples, before the three taps, Q29
    // Per block.
    Transposition modulator_;
    i32 amount_target_, feedback_target_;
};
}  // namespace weave
