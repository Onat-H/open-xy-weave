#pragma once
// Plaits' SnareDrumEngine (plaits/dsp/engine/snare_drum_engine.cc) with its
// AnalogSnareDrum and SyntheticSnareDrum (plaits/dsp/drums), in fixed point.
#include "drums_dsp.h"

namespace weave {
namespace drums {
// The square root of x (Q31), Q31: a bit at a time, once a block.
inline i32 square_root(i32 x) {
    u64 value = static_cast<u64>(x < 0 ? 0 : x) << 31, root = 0;
    for (u64 bit = static_cast<u64>(1) << 62; bit; bit >>= 2) {
        if (value >= root + bit) {
            value -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
    }
    return root >= static_cast<u64>(kOne31) ? kOne31 : static_cast<i32>(root);
}

// Plaits' SNAPPY mapping: 1.1 snappy - 0.05 within 0..1, Q31.
inline i32 snappiness(i32 snappy) {
    const i32 s = mul(snappy, 1181116006) - 53687091;  // Q30
    return s <= 0 ? 0 : s >= kOne30 ? kOne31 : s * 2;
}

// Plaits' decay_xt: d (1 + d (d - 1)), Q31.
inline i32 extended_decay(i32 d) { return mul(d, kOne31 - mul(d, kOne31 - d)); }

// Plaits' AnalogSnareDrum, an 808 snare: a trigger pulse rings five
// band-pass resonators (the 808's two modes, three more with TIMBRE above
// 2/3), soft-clipped, plus rectified noise through a band-pass, mixed by
// HARMONICS (snappy). One noise draw a sample. Q29.
class AnalogSnareDrum {
 public:
    static const int kModes = 5;

    void init() {
        pulse_remaining_ = 0;
        pulse_ = pulse_lp_ = 0;
        noise_envelope_ = 0;
        for (int i = 0; i < kModes; ++i) resonator_[i].init();
        noise_filter_.init();
        f0_ = 0;
        q_ = 0;
        modes_ = 2;
    }

    // Per block: TIMBRE (tone), MORPH (decay), HARMONICS (snappy), accent.
    void prepare(i32 tone, i32 decay, i32 snappy, i32 accent) {
        // q = 2000 2^(84 decay_xt / 12), Q8.
        const u32 q = times(512000u, transposition(mul(extended_decay(decay), 84 << 16)), 0xffffffffu);
        if (q != q_) {
            q_ = q;
            f0_ = 0;  // recompute the resonators
        }
        // 1 - 0.0017 2^(-decay (50 + 10 snappy) / 12).
        const i32 semitones = mul(decay, (50 << 16) + mul(snappy, 10 << 16));
        noise_envelope_decay_ = float_decay(static_cast<i32>(times(3650722u, transposition(-semitones), 0x7fffffffu)));
        exciter_leak_ = mul(mul(snappy, kOne31 - (snappy >> 1)), 429496730);  // snappy (2 - snappy) 0.1
        snappy_ = snappiness(snappy);
        pulse_height_ = (3 << 27) + mul(accent, 7 << 27);  // Q27
        // The modes' gains, Q28.
        if (tone < 1431656448) {  // 0.666667: 808-style, two modes
            const i32 t = tone + (tone >> 1), rest = kOne31 - t;  // 1.5 tone
            gain_[0] = 402653184 + mul(mul(rest, rest), 1207959552);  // 1.5 + 4.5 (1 - t)^2
            gain_[1] = mul(t, 536870912) + 40265318;                 // 2 t + 0.15
            gain_[2] = gain_[3] = gain_[4] = 0;
        } else {  // what the 808 could have been with extra modes
            i32 t = (tone - 1431656448) * 3;
            modes_ = kModes;
            gain_[0] = 402653184 - mul(t, 134217728);  // 1.5 - 0.5 t
            gain_[1] = 577136230 - mul(t, 187904819);  // 2.15 - 0.7 t
            for (int i = 2; i < kModes; ++i) {
                gain_[i] = t >> 3;
                t = mul(t, t);
            }
        }
    }

    void render(bool trigger, u32 f0, Random& random, i32* out) {
        if (f0 != f0_) {
            f0_ = f0;
            static const u32 kRatios[kModes] = {536870912u, 1073741824u, 1707249500u, 2233382994u, 3017214525u};  // 1, 2, 3.18, 4.16, 5.62, Q29
            for (int i = 0; i < kModes; ++i) {
                const u64 product = wide(f0, kRatios[i]) >> 29;
                const u32 f = product >= kMaxMode ? kMaxMode : static_cast<u32>(product);
                // Resonance 1 + f q (q / 4 above the first mode), Q40.
                const u64 resonance = (static_cast<u64>(1) << 40) + wide(f, i == 0 ? q_ : q_ >> 2);
                resonator_[i].set(tan_fast(f), inverse_q31(resonance, 40) >> 1);
            }
            const u32 f_noise = f0 >= kMaxMode >> 4 ? kMaxMode : f0 << 4;  // min(16 f0, 0.499)
            const u64 resonance = (static_cast<u64>(1) << 32) + static_cast<u64>(f_noise) + (f_noise >> 1);  // 1 + 1.5 f
            noise_filter_.set(tan_fast(f_noise), inverse_q31(resonance, 32) >> 1);
        }
        if (trigger) {
            pulse_remaining_ = kTriggerPulseDuration;
            noise_envelope_ = kOne30;  // 2.0, Q29
        }
        const i32 dry = kOne31 - snappy_;
        const int modes = modes_;
        for (unsigned i = 0; i < kChunk; ++i) {
            // Q45 / Q46
            i32 pulse;
            if (pulse_remaining_) {
                --pulse_remaining_;
                pulse = pulse_remaining_ ? pulse_height_ : pulse_height_ - (1 << 27);
                pulse_ = pulse;
            } else {
                pulse_ = mul(pulse_, kPulseDecay);
                pulse = pulse_;
            }
            // R189 / C57 / R190 + C58 / C59 / R197 / R196 / IC14
            pulse_lp_ += mul(pulse - pulse_lp_, 1610612736);  // 0.75

            const i32 first = pulse - pulse_lp_ + mul(pulse, 12884902);  // + 0.006 pulse, Q27
            const i32 others = mul(pulse, 55834575);                     // 0.026 pulse
            i32 shell = 0;  // Q26
            // The upper modes join once TIMBRE has passed 2/3 and then keep
            // ringing, as in Plaits. Below it they have no gain; unlike
            // Plaits' they have not rung either, so TIMBRE raised after the
            // strike brings them in without its ring.
            for (int k = 0; k < modes; ++k) {
                const i32 excitation = k == 0 ? first : others;
                i32 mode = resonator_[k].band_pass(excitation);
                if (excitation) mode += mul(excitation, exciter_leak_);
                shell += mul(gain_[k], mode) * 4;
            }
            const i32 clipped = soft_clip(shell);

            // C56 / R194 / Q48 / C54 / R188 / D54
            i32 noise = static_cast<i32>(random.word() ^ kHalfCycle);  // 2 GetFloat() - 1, Q31
            if (noise < 0) noise = 0;
            noise_envelope_ = mul(noise_envelope_, noise_envelope_decay_);
            noise = mul(mul(noise, noise_envelope_), snappy_) >> 2;  // noise envelope snappy 2, Q26

            // C66 / R201 / C67 / R202 / R203 / Q49
            noise = noise_filter_.band_pass(noise);

            // IC13
            const i32 sum = noise + (mul(clipped, dry) >> 5);  // Q26
            out[i] = clamp(sum, -(1 << 28), 1 << 28) * 8;
        }
    }

 private:
    static const int kTriggerPulseDuration = 44;  // 1 ms
    static const i32 kPulseDecay = 1660525824;    // 1 - 1 / 4.41 (0.1 ms)
    static const u32 kMaxMode = 2143188736u;      // 0.499

    int pulse_remaining_;
    i32 pulse_, pulse_lp_;   // Q27
    i32 noise_envelope_;     // Q29
    Svf resonator_[kModes];  // Q27
    Svf noise_filter_;       // Q26
    u32 f0_, q_;             // q Q8
    int modes_;              // the modes that ring
    // Per block.
    i32 noise_envelope_decay_, exciter_leak_, snappy_, pulse_height_;
    i32 gain_[kModes];       // Q28
};

// Plaits' SyntheticSnareDrum, a 909 snare: two coupled distorted sines, a
// drum whose envelope has a long tail, plus noise through a band-pass whose
// envelope holds for 40 to 70 ms, mixed by HARMONICS (snappy); TIMBRE sets
// the FM (a pitch sweep). One noise draw a sample. Q29.
class SyntheticSnareDrum {
 public:
    void init() {
        phase_[0] = phase_[1] = 0;
        drum_amplitude_ = snare_amplitude_ = 0;
        fm_ = 0;
        hold_counter_ = 0;
        drum_lp_.init();
        snare_hp_.init();
        snare_lp_.init();
        f0_ = 0;
        snappy_ = fm_amount_ = -1;
    }

    // Per block: TIMBRE (FM amount), MORPH (decay), HARMONICS (snappy), accent.
    void prepare(i32 fm_amount, i32 decay, i32 snappy, i32 accent) {
        const i32 decay_xt = extended_decay(decay);
        fm_amount = mul(fm_amount, fm_amount);
        if (fm_amount != fm_amount_) {
            fm_amount_ = fm_amount;
            f0_ = 0;  // recompute the coupling
        }
        // 1 - 2^((-72 decay_xt - 12 fm + 7 snappy) / 12) / 661.5.
        const i32 drum = -mul(decay_xt, 72 << 16) - mul(fm_amount, 12 << 16) + mul(snappy, 7 << 16);
        drum_decay_ = float_decay(static_cast<i32>(times(3246385u, transposition(drum), 0x7fffffffu)));
        // 1 - 2^((-60 decay - 7 snappy) / 12) / 441.
        const i32 snare = -mul(decay, 60 << 16) - mul(snappy, 7 << 16);
        snare_decay_ = float_decay(static_cast<i32>(times(4869578u, transposition(snare), 0x7fffffffu)));
        const i32 s = snappiness(snappy);
        if (s != snappy_) {
            snappy_ = s;
            f0_ = 0;  // recompute the filters
        }
        drum_level_ = square_root(kOne31 - s);
        snare_level_ = square_root(s);
        // (0.04 + 0.03 decay) 44100 samples.
        hold_ = 1764 + static_cast<int>(wide(static_cast<u32>(decay), 1323u) >> 31);
        level_ = 644245094 + mul(accent, 1503238554);  // 0.3 + 0.7 accent
    }

    void render(bool trigger, u32 f0, Random& random, i32* out) {
        if (f0 != f0_) {
            f0_ = f0;
            const u32 f_min = f0 >= kHalfCycle / 10 ? kHalfCycle : f0 * 10;  // min(10 f0, 0.5)
            const u32 f_max = f0 >= kHalfCycle / 35 ? kHalfCycle : f0 * 35;  // min(35 f0, 0.5)
            snare_hp_.set(tan_fast(f_min));
            // Resonance 0.5 + 2 snappy (Q31, as u64): r = 1 / it, Q30.
            snare_lp_.set(tan_fast(f_max), inverse_q31(static_cast<u64>(kOne30) + static_cast<u64>(snappy_) * 2, 30));
            // 3 f0, held at 0.5 (Plaits' tangent runs past it above 7.3 kHz).
            drum_lp_.set(tan_fast(f0 >= kHalfCycle / 3 ? kHalfCycle : f0 * 3));
            // ((0.125 - f0) 8)^2 fm, within 0..1.
            const i32 near = f0 >= 536870912u ? 0 : kOne31 - static_cast<i32>(f0 << 2);
            reset_noise_amount_ = mul(mul(near, near), fm_amount_);
        }
        if (trigger) {
            snare_amplitude_ = drum_amplitude_ = level_;
            fm_ = kOne31;
            phase_[0] = phase_[1] = 0;
            hold_counter_ = hold_;
        }
        // The 909's oscillator coupling: an offset of the wrap point.
        const i32 coupling = mul(reset_noise_amount_, 53687091) >> 2;  // 0.025 amount, Q29
        const bool coupled = reset_noise_amount_ > 214748365;           // above 0.1
        for (unsigned i = 0; i < kChunk; ++i) {
            // The drum's envelope decays every other sample below 0.03.
            if (drum_amplitude_ > 64424509 || (i & 1)) drum_amplitude_ = mul(drum_amplitude_, drum_decay_);
            if (hold_counter_) {
                --hold_counter_;
            } else {
                snare_amplitude_ = mul(snare_amplitude_, snare_decay_);
            }
            fm_ = mul(fm_, kFmDecay);

            const i32 reset_noise = (phase_[0] > kOne29 / 2 ? -coupling : coupling) + (phase_[1] > kOne29 / 2 ? -coupling : coupling);
            // f0 (1 + 4 fm amount), held below 0.68 (where 1.47 f wraps once a sample).
            const i32 swing = (1 << 28) + (mul(fm_amount_, fm_) >> 1);  // Q28
            const i32 f = minimum(mul(static_cast<i32>(f0), swing), 365072220);  // Q29
            phase_[0] += f;
            phase_[1] += mul(f, 1578400481) * 2;  // 1.47 f
            for (int k = 0; k < 2; ++k) {
                if (coupled) {
                    if (phase_[k] >= kOne29 + reset_noise) phase_[k] = kOne29 - phase_[k];
                } else if (phase_[k] >= kOne29) {
                    phase_[k] -= kOne29;
                }
            }

            i32 drum = -107374182 + mul(distorted_sine(phase_[0]), 1288490189) + mul(distorted_sine(phase_[1]), 536870912);  // Q30
            drum = mul(mul(drum, drum_amplitude_), drum_level_) >> 1;  // Q29
            // A one-pole's state reaches (1 + 2 g) times its input's peak, 10
            // times near Nyquist (g 4.6): both run at Q26.
            drum = drum_lp_.low_pass(drum >> 3);

            // GetFloat(), Q28, filtered at half scale: the resonant low-pass
            // overshoots 1.
            const i32 noise = static_cast<i32>(random.word() >> 5);
            i32 snare = snare_hp_.high_pass(snare_lp_.low_pass(noise) >> 2) * 8;
            // (snare + 0.1) (amplitude + fm) level, Q27.
            snare = mul(mul(snare + 26843546, (snare_amplitude_ >> 1) + (fm_ >> 1)), snare_level_);
            out[i] = clamp(snare + drum * 2, -(1 << 29), 1 << 29) * 4;
        }
    }

 private:
    // Plaits' DistortedSine of the 909: a triangle offset by -1.3 through
    // 2 x / (1 + |x|). Q30.
    static i32 distorted_sine(i32 phase) {
        const i32 folded = phase < kOne29 / 2 ? phase : kOne29 - phase;  // Q29
        return soft((folded * 2 - 348966093) >> 2);  // 4 folded - 1.3, Q28 to Q26
    }

    static const i32 kFmDecay = 2140527104;  // 1 - 1 / 308.7 (7 ms)

    i32 phase_[2];  // Q29, signed: the coupling reflects them below zero
    i32 drum_amplitude_, snare_amplitude_, fm_;  // Q31
    int hold_counter_;
    OnePole drum_lp_, snare_hp_;  // Q26
    Svf snare_lp_;                // Q28
    i32 snappy_;
    u32 f0_;
    i32 reset_noise_amount_;
    // Per block.
    i32 fm_amount_, drum_decay_, snare_decay_, drum_level_, snare_level_, level_;
    int hold_;
};
}  // namespace drums

// Plaits' SnareDrumEngine, "analog snare drum model". OUT: an 808-style
// snare, resonators and filtered noise. AUX: a 909-style synthetic snare,
// two distorted sines and filtered noise. TIMBRE sets the tone (OUT: the
// balance of the modes, with three more above 2/3; AUX: the FM sweep), MORPH
// the decay, HARMONICS how snappy (the noise's share). Each note strikes
// once.
class SnareDrumEngine {
 public:
    static const bool kPorted = true;

    void init() {
        analog_.init();
        synthetic_.init();
        random_.init();
        trigger_ = false;
        held_.init();
    }

    void prepare(const Controls& c, u32) {
        trigger_ = (c.trigger & kTriggerRisingEdge) != 0;
        if (held_.same(c, 0)) return;
        analog_.prepare(c.timbre, c.morph, c.harmonics, c.accent);
        synthetic_.prepare(c.timbre, c.morph, c.harmonics, c.accent);
    }

    // OUT and AUX are independent; an unheard one's noise draws are skipped.
    void render(unsigned chunk, u32 f0, i32* out, i32* aux, bool want_out, bool want_aux) {
        f0 = clampu(f0, drums::kMinDrumFrequency, drums::kMaxDrumFrequency);
        const bool trigger = trigger_ && chunk == 0;
        if (want_out) {
            analog_.render(trigger, f0, random_, out);
        } else {
            for (unsigned i = 0; i < kChunk; ++i) out[i] = 0;
            drums::skip(random_, drums::kSkip16A, drums::kSkip16C);
        }
        if (want_aux) {
            synthetic_.render(trigger, f0, random_, aux);
        } else {
            for (unsigned i = 0; i < kChunk; ++i) aux[i] = 0;
            drums::skip(random_, drums::kSkip16A, drums::kSkip16C);
        }
    }

 private:
    drums::AnalogSnareDrum analog_;
    drums::SyntheticSnareDrum synthetic_;
    Random random_;
    bool trigger_;
    HeldControls held_;
};
}  // namespace weave
