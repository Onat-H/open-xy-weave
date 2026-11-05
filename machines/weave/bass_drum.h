#pragma once
// Plaits' BassDrumEngine (plaits/dsp/engine/bass_drum_engine.cc) with its
// AnalogBassDrum and SyntheticBassDrum (plaits/dsp/drums) and Overdrive
// (plaits/dsp/fx/overdrive.h), in fixed point.
#include "drums_dsp.h"

namespace weave {
namespace drums {
// Plaits' Diode: x above zero, 0.7 * 2x / (1 + |2x|) below. Q27.
inline i32 diode(i32 x) {
    if (x >= 0) return x;
    return mul(soft(x), 1503238554) >> 4;  // 2x in Q26 is x in Q27
}

// Plaits' AnalogBassDrum, an 808 bass drum: a trigger pulse rings a
// bridged-T resonator (an Svf, its frequency swept by an FM pulse and by its
// own low-passed output) through a tone low-pass. Its coefficients follow
// the frequency every sample, so their two quotients are division-free
// reciprocals.
class AnalogBassDrum {
 public:
    void init() {
        pulse_remaining_ = 0;
        fm_pulse_remaining_ = 0;
        pulse_ = pulse_height_ = pulse_lp_ = 0;
        fm_pulse_lp_ = retrig_pulse_ = 0;
        lp_out_ = tone_lp_ = 0;
        state_1_ = state_2_ = 0;
        f0_ = 0;
        f_ = 0;
        q_ = 0;
    }

    // Per block: TIMBRE (tone), MORPH (decay), the attack and self FM amounts
    // from HARMONICS, and the accent.
    void prepare(i32 tone, i32 decay, i32 attack_fm, i32 self_fm, i32 accent) {
        tone_ = transposition(mul(tone, 108 << 16));
        // q = 1500 * 2^(80 decay / 12) as q / 2^18, Q31.
        const i32 q = static_cast<i32>(times(12288000u, transposition(mul(decay, 80 << 16)), 0x7fffffffu));
        if (q != q_) {
            q_ = q;
            f_ = 0;  // recompute the coefficients
        }
        exciter_leak_ = mul(tone, 171798692) + 42949673;  // 0.08 (tone + 0.25)
        attack_fm_ = mul(attack_fm, 912680550);            // 1.7 amount / 4
        self_fm_ = mul(self_fm, 171798692);                // 0.08 amount
        self_fm_07_ = mul(self_fm_, 1503238554) >> 2;      // 0.7 of it, Q31 x Q31 to Q29
        pulse_height_ = (3 << 27) + mul(accent, 7 << 27);  // 3 + 7 accent, Q27
    }

    void render(bool trigger, u32 f0, i32* out) {
        const i32 tone_f = static_cast<i32>(times(f0 << 1, tone_, 0x7fffffffu));  // min(4 f0 2^(108 tone / 12), 1)
        if (f0 != f0_) {
            f0_ = f0;
            // 0.001 / f0, Q27: 0.001 2^59 / f0 through f0's reciprocal.
            const Reciprocal r = reciprocal(f0);
            const i32 s = mul(r.scale, 1099511628);  // 0.001 2^40
            scale_ = r.shift >= 12 ? s << (r.shift - 12) : s >> (12 - r.shift);
            f_ = 0;  // recompute the coefficients
        }
        if (trigger) {
            pulse_remaining_ = kTriggerPulseDuration;
            fm_pulse_remaining_ = kFmPulseDuration;
            lp_out_ = 0;
        }
        for (unsigned i = 0; i < kChunk; ++i) {
            // Q39 / Q40
            i32 pulse;
            if (pulse_remaining_) {
                --pulse_remaining_;
                pulse = pulse_remaining_ ? pulse_height_ : pulse_height_ - (1 << 27);
                pulse_ = pulse;
            } else {
                pulse_ = mul(pulse_, kPulseDecay);
                pulse = pulse_;
            }
            // C40 / R163 / R162 / D83; at rest (both zero) it stays zero.
            if (pulse || pulse_lp_) {
                pulse_lp_ += mul(pulse - pulse_lp_, kPulseFilter);
                pulse = diode(pulse - pulse_lp_ + mul(pulse, 94489281));  // + 0.044 pulse
            }

            // Q41 / Q42
            i32 fm_pulse = 0;
            if (fm_pulse_remaining_) {
                --fm_pulse_remaining_;
                fm_pulse = kOne31;
                // C39 / C52
                retrig_pulse_ = fm_pulse_remaining_ ? 0 : -1717986918;  // -0.8
            } else {
                // C39 / R161
                retrig_pulse_ = mul(retrig_pulse_, kRetrigDecay);
            }
            i32 swing = kOne29;  // the frequency f0 (1 + attack FM + self FM), Q29
            if (fm_pulse || fm_pulse_lp_) {
                fm_pulse_lp_ += mul(fm_pulse - fm_pulse_lp_, kPulseFilter);
                swing += mul(fm_pulse_lp_, attack_fm_);  // 1.7 lp amount
            }

            // Q43 and R170 leakage
            if (self_fm_) {
                // punch = 0.7 + Diode(10 lp_out - 1): 0.7 (1 + 2x / (1 + |2x|)) below
                // zero. lp_out is held within 1.5, far beyond its reach. Q27.
                const i32 x = clamp(lp_out_, -(3 << 27), 3 << 27) * 5 - (1 << 27);
                swing += x >= 0 ? mul(93952410 + x, self_fm_) * 4 : mul(kOne31 + soft(x), self_fm_07_);
            }
            const i32 f30 = clamp(mul(static_cast<i32>(f0), swing), 0, 429496730);  // within 0..0.4, Q30
            if (static_cast<u32>(f30) != f_) coefficients(static_cast<u32>(f30));

            // The resonator, its band-pass and low-pass outputs. stmlib's Svf
            // with g distributed: g hp = (g in - g (r + g) s1 - g s2) h, so
            // the excitation enters scaled by g 0.001 / f0, at most 0.02,
            // and every term stays near the states' range.
            const i32 x = pulse - (mul(retrig_pulse_, 429496730) >> 4);  // pulse - 0.2 retrig, Q27
            const i32 u = mul(x, gs_) * 2;                                 // Q28
            const i32 ghp = mul(u - mul(d_, state_1_) * 4 - mul(g_, state_2_) * 4, h_);
            const i32 bp = ghp + state_1_;
            state_1_ = ghp + bp;
            const i32 gbp = mul(g_, bp) * 4;
            lp_out_ = gbp + state_2_;
            state_2_ = gbp + lp_out_;

            tone_lp_ += mul(tone_f, (pulse ? mul(pulse, exciter_leak_) * 2 : 0) + bp - tone_lp_);
            out[i] = tone_lp_;  // Q28
        }
    }

 private:
    // stmlib's Svf::set_f_q<FREQUENCY_DIRTY>(f, 1 + q f) at f (Q30), as g,
    // d = r g + g^2 and h = 1 / (1 + d), with gs = g 0.001 / f0. The decay
    // rests on r g, the small part of d: Q29 keeps it within 1e-4 even at
    // the longest decays, and the decay moves by no more.
    void coefficients(u32 f30) {
        f_ = f30;
        g_ = tan_dirty(f30 << 2);                                // Q29, at most 2.0
        const i32 qf = mul(q_, static_cast<i32>(f30));            // q f, Q12
        const Reciprocal rq = inverse((1u << 12) + static_cast<u32>(qf));  // 1 / (1 + q f) = scale 2^(shift - 50)
        d_ = (mul(g_, rq.scale) >> (19 - rq.shift)) + mul(g_, g_) * 4;     // r g + g^2, Q29, below 4
        const Reciprocal rh = inverse((1u << 29) + static_cast<u32>(d_));  // 1 + d, Q29: shift 0 to 2
        h_ = rh.scale >> (2 - rh.shift);                                     // 1 / (1 + d), Q31
        gs_ = mul(g_, scale_) * 64;                               // Q31
    }

    static const int kTriggerPulseDuration = 44;  // 1 ms
    static const int kFmPulseDuration = 264;      // 6 ms
    static const i32 kPulseDecay = 1904004736;    // 1 - 1 / 8.82 (0.2 ms)
    static const i32 kPulseFilter = 486957760;    // 1 / 4.41 (0.1 ms)
    static const i32 kRetrigDecay = 2146509696;   // 1 - 1 / 2205 (50 ms)

    int pulse_remaining_, fm_pulse_remaining_;
    i32 pulse_, pulse_height_, pulse_lp_;  // Q27
    i32 fm_pulse_lp_, retrig_pulse_;       // Q31
    i32 lp_out_, tone_lp_;                 // Q28
    i32 state_1_, state_2_;                // the resonator, Q28
    u32 f0_, f_;                           // f_ Q30
    i32 scale_;                            // Q27
    i32 g_, d_, h_, gs_;
    // Per block.
    Transposition tone_;
    i32 q_, exciter_leak_, attack_fm_, self_fm_, self_fm_07_;
};

// Plaits' Overdrive: a soft clipper whose pre-gain rises with drive and whose
// post-gain undoes it at small levels, both ramped over the chunk. Q28 in,
// Q29 out.
class Overdrive {
 public:
    void init() { pre_gain_ = post_gain_ = 0; }

    // drive Q31, within 0.5..1.
    void process(i32 drive, i32* in_out) {
        const i32 drive_2 = mul(drive, drive);
        const i32 pre_gain_a = drive >> 6;                                    // 0.5 drive, Q26
        const i32 pre_gain_b = mul(mul(mul(drive_2, drive_2), drive), 1610612736);  // 24 drive^5, Q26
        const i32 pre_gain = pre_gain_a + mul(pre_gain_b - pre_gain_a, drive_2);
        const i32 squashed = mul(drive, kOne30 - (drive >> 2)) * 4;            // drive (2 - drive), Q31
        const i32 level = soft_clip(22145926 + mul(squashed, pre_gain - 22145926));  // 0.33 + ..., Q26
        const i32 post_gain = inverse_q31(static_cast<u64>(level), 29);       // Q29
        Ramp pre(pre_gain_, pre_gain), post(post_gain_, post_gain);
        for (unsigned i = 0; i < kChunk; ++i) {
            const i32 x = mul(pre.next(), in_out[i]) * 8;  // Q26
            in_out[i] = mul(soft_clip(x), post.next());
        }
        pre_gain_ = pre.value;
        post_gain_ = post.value;
    }

 private:
    i32 pre_gain_, post_gain_;  // Q26, Q29
};

// Plaits' SyntheticBassDrum: a distorted sine whose phase an FM envelope
// sweeps and phase noise dirties, through a transistor VCA, with a click and
// noise transient, through a tone low-pass. Two noise draws a sample. Q29.
class SyntheticBassDrum {
 public:
    void init() {
        phase_ = 0;
        phase_noise_ = 0;
        f0_ = 0;
        fm_ = fm_lp_ = 0;
        body_env_ = body_env_lp_ = 0;
        transient_env_ = transient_env_lp_ = 0;
        body_env_pulse_width_ = fm_pulse_width_ = 0;
        tone_lp_ = 0;
        click_lp_ = click_hp_ = 0;
        click_filter_.init();
        click_filter_.set(tan_fast(486957728u), 536870912);  // 5 kHz, resonance 2
        noise_lp_ = noise_hp_ = 0;
    }

    // Per block: TIMBRE (tone, the transient level), MORPH (decay), the
    // dirtiness and the FM envelope's amount and decay, and the accent.
    void prepare(i32 tone, i32 decay, i32 dirtiness, i32 fm_amount, i32 fm_decay, i32 accent) {
        decay = mul(decay, decay);
        fm_decay = mul(fm_decay, fm_decay);
        tone_ = transposition(mul(tone, 108 << 16));
        transient_level_ = tone;
        dirtiness_ = dirtiness;
        fm_amount_ = mul(fm_amount, 939524096);  // 3.5 amount, Q28
        // 1 - 1 / (0.008 (1 + 4 fm_decay) 44100), one division a block.
        const u32 samples = 23121101u + static_cast<u32>(mul(fm_decay, 92484403));  // 352.8 (1 + 4 d), Q16
        fm_decay_ = float_decay(inverse_q31(samples, 16));
        // 1 - 2^(-60 decay / 12) / 882.
        body_env_decay_ = float_decay(static_cast<i32>(times(2434789u, transposition(-mul(decay, 60 << 16)), 0x7fffffffu)));
        level_ = 644245094 + mul(accent, 1503238554);  // 0.3 + 0.7 accent
    }

    void render(bool trigger, u32 f0, Random& random, i32* out) {
        const i32 tone_f = static_cast<i32>(times(f0 << 1, tone_, 0x7fffffffu));  // min(4 f0 2^(9 tone), 1)
        const i32 clean = f0 >= 536870912u ? 0 : kOne31 - static_cast<i32>(f0 << 2);  // max(1 - 8 f0, 0)
        dirt_ = mul(dirtiness_, clean);
        if (trigger) {
            fm_ = kOne31;
            body_env_ = transient_env_ = level_;
            body_env_pulse_width_ = 44;  // 1 ms
            fm_pulse_width_ = 57;        // 1.3 ms
        }
        Ramp f0_mod(static_cast<i32>(f0_), static_cast<i32>(f0));
        for (unsigned i = 0; i < kChunk; ++i) {
            phase_noise_ += mul((static_cast<i32>(random.word() - kHalfCycle) >> 1) - phase_noise_, 4294967);  // 0.002

            if (fm_pulse_width_) {
                --fm_pulse_width_;
                phase_ = 1u << 30;  // 0.25
            } else {
                fm_ = mul(fm_, fm_decay_);
                const i32 fm = (1 << 28) + mul(fm_amount_, fm_lp_);              // 1 + 3.5 amount lp, Q28
                const i32 increment = minimum(mul(f0_mod.next(), fm), 1 << 28);  // min(f0 fm, 0.5), Q29
                phase_ += static_cast<u32>(increment) << 3;
            }

            if (body_env_pulse_width_) {
                --body_env_pulse_width_;
            } else {
                body_env_ = mul(body_env_, body_env_decay_);
                transient_env_ = mul(transient_env_, kTransientDecay);
            }
            body_env_lp_ += mul(body_env_ - body_env_lp_, 214748365);  // 0.1
            transient_env_lp_ += mul(transient_env_ - transient_env_lp_, 214748365);
            fm_lp_ += mul(fm_ - fm_lp_, 214748365);

            const i32 body = distorted_sine(phase_);
            const i32 transient = click(body_env_pulse_width_ ? 0 : kOne30) + noise(random);  // Q29
            i32 mix = -transistor_vca(body, body_env_lp_);
            mix -= mul(mul(transient, transient_env_lp_), transient_level_);
            tone_lp_ += mul(tone_f, mix - tone_lp_);
            out[i] = tone_lp_;
        }
        f0_ = static_cast<u32>(f0_mod.value);
    }

 private:
    // Plaits' DistortedSine: the phase, dirtied by its noise, through a
    // triangle into 2 x / (1 + |x|), crossfaded toward a clean sine. A phase
    // pushed below zero is not wrapped, as in Plaits. Q30.
    i32 distorted_sine(u32 phase) const {
        i32 p = static_cast<i32>(phase >> 2) + (mul(phase_noise_, dirt_) >> 1);  // Q30
        if (p >= kOne30) p -= kOne30;
        const i32 folded = p < (1 << 29) ? p : kOne30 - p;
        const i32 sine_of_triangle = soft((folded * 2 - kOne29) >> 3);  // 2 tri / (1 + |tri|) is soft(tri) in Q30
        const i32 clean = sine(static_cast<u32>(p) * 4u + 0xc0000000u);  // Sine(p + 0.75)
        return sine_of_triangle + mul(clean - sine_of_triangle, kOne31 - dirt_);
    }
    // Plaits' TransistorVCA: s = (s - 0.6) gain, 3 s / (2 + |s|) + 0.3 gain. Q29.
    static i32 transistor_vca(i32 s, i32 gain) {
        const i32 x = mul(s - 644245094, gain);  // Q30
        return mul(soft(x >> 5), 1610612736) + (mul(gain, 644245094) >> 2);  // 3 soft(s / 2), Q29
    }
    // SyntheticBassDrumClick: a slewed step, high-passed, low-passed. Q29.
    i32 click(i32 in) {
        const i32 error = in - click_lp_;
        click_lp_ += mul(error, error > 0 ? kOne30 : 214748365);  // 0.5 up, 0.1 down
        click_hp_ += mul(click_lp_ - click_hp_, 85899346);       // 0.04
        return click_filter_.low_pass((click_lp_ - click_hp_) >> 1);
    }
    // SyntheticBassDrumAttackNoise: uniform noise band-passed by two one-poles. Q29.
    i32 noise(Random& random) {
        noise_lp_ += mul(static_cast<i32>(random.word() >> 1) - noise_lp_, 107374182);  // 0.05
        noise_hp_ += mul(noise_lp_ - noise_hp_, 10737418);                            // 0.005
        return (noise_lp_ - noise_hp_) >> 2;
    }

    static const i32 kTransientDecay = 2137744512;  // 1 - 1 / 220.5 (5 ms)

    u32 phase_;
    i32 phase_noise_;  // Q31
    u32 f0_;           // the interpolated frequency
    i32 fm_, fm_lp_, body_env_, body_env_lp_, transient_env_, transient_env_lp_;  // Q31
    int body_env_pulse_width_, fm_pulse_width_;
    i32 tone_lp_;      // Q29
    i32 click_lp_, click_hp_;  // Q30
    Svf click_filter_;
    i32 noise_lp_, noise_hp_;  // Q31
    i32 dirt_;                 // this chunk's
    // Per block.
    Transposition tone_;
    i32 transient_level_, dirtiness_, fm_amount_, fm_decay_, body_env_decay_, level_;
};
}  // namespace drums

// Plaits' BassDrumEngine, "analog bass drum model". OUT: an 808-style bass
// drum, its resonator ringing at the note, through an overdrive. AUX: a
// synthetic bass drum, a distorted sine with a click. TIMBRE sets the tone
// (the low-pass, and AUX's click level), MORPH the decay, HARMONICS the
// attack FM (to 25) then the self FM and drive on OUT, and the FM envelope's
// depth (to 50) then its length on AUX. Each note strikes once.
class BassDrumEngine {
 public:
    static const bool kPorted = true;

    void init() {
        analog_.init();
        overdrive_.init();
        synthetic_.init();
        random_.init();
        trigger_ = false;
        drive_ = 0;
        held_.init();
    }

    void prepare(const Controls& c, u32) {
        trigger_ = (c.trigger & kTriggerRisingEdge) != 0;
        if (held_.same(c, 0)) return;
        const i32 h = c.harmonics;
        const i32 attack_fm = h >= 536870912 ? kOne31 : h * 4;                         // min(4 h, 1)
        const i32 self_fm = h <= 536870912 ? 0 : h >= 1073741824 ? kOne31 : (h - 536870912) * 4;  // 4 h - 1 within 0..1
        analog_.prepare(c.timbre, c.morph, attack_fm, self_fm, c.accent);
        drive_ = h <= kOne30 ? 0 : (h - kOne30) * 2;  // max(2 h - 1, 0)
        const i32 dirtiness = 858993459 - (mul(c.morph, c.morph) >> 2);  // 0.4 - 0.25 morph^2
        synthetic_.prepare(c.timbre, c.morph, dirtiness, h >= kOne30 ? kOne31 : h * 2, drive_, c.accent);
    }

    // OUT and AUX are independent; AUX's noise draws are skipped with it.
    void render(unsigned chunk, u32 f0, i32* out, i32* aux, bool want_out, bool want_aux) {
        f0 = clampu(f0, drums::kMinDrumFrequency, drums::kMaxDrumFrequency);
        const bool trigger = trigger_ && chunk == 0;
        if (want_out) {
            analog_.render(trigger, f0, out);
            // 0.5 + 0.5 drive max(1 - 16 f0, 0).
            const i32 high = f0 >= 268435456u ? 0 : kOne31 - static_cast<i32>(f0 << 3);
            overdrive_.process(kOne30 + (mul(drive_, high) >> 1), out);
        } else {
            for (unsigned i = 0; i < kChunk; ++i) out[i] = 0;
        }
        if (want_aux) {
            synthetic_.render(trigger, f0, random_, aux);
        } else {
            for (unsigned i = 0; i < kChunk; ++i) aux[i] = 0;
            drums::skip(random_, drums::kSkip32A, drums::kSkip32C);
        }
    }

 private:
    drums::AnalogBassDrum analog_;
    drums::Overdrive overdrive_;
    drums::SyntheticBassDrum synthetic_;
    Random random_;
    bool trigger_;
    i32 drive_;
    HeldControls held_;
};
}  // namespace weave
