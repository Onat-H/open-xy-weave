#pragma once
// Plaits' VirtualAnalogVCFEngine (plaits/dsp/engine2/virtual_analog_vcf_engine.cc), "classic waveshapes with filter", in fixed point.
#include "engines.h"
#include "vcfpd_filter.h"

namespace weave {
// A variable saw-to-square oscillator and a square sub-oscillator an octave
// down (0.501 times the note, beating slowly), soft-clipped into two
// state-variable low-passes in series. HARMONICS: the resonance, none from
// 0.375 to 0.625 and rising toward either end (a Q of 48 there); a second,
// gentler stage fades in below 0.65, fully from 0.4 down (24 dB per octave);
// the drive into both rises with HARMONICS. TIMBRE: the cutoff, from two
// octaves below the note to eight above. MORPH: saw, square, a pulse
// narrowing to 2%, back to square; the sub fades in below 0.2 and above 0.8.
// AUX: the first stage's high-pass output.
class VirtualAnalogVcfEngine {
 public:
    static const bool kPorted = true;

    void init() {
        oscillator_.init();
        sub_oscillator_.init();
        svf_[0].init();
        svf_[1].init();
        sub_gain_ = cutoff_ = stage2_gain_ = q_ = gain_ = 0;
        primed_ = false;
        held_q_ = held_cutoff_ = -1;  // none yet: neither is ever negative
    }

    void prepare(const Controls& c, u32) {
        const i32 m = c.morph, h = c.harmonics;
        // Saw (0.5) to square (1): (morph - 0.25) * 2 + 0.5 within 0.5..1.
        shape_ = m < (1 << 29) ? kOne30 : m >= kOne30 ? kOne31 : m * 2;
        // Pulse width (morph - 0.5) * 2 + 0.5, or 2.5 - 2 morph above 0.75,
        // within 0.5..0.98; Q31.
        const u32 pw = m > 1610612736 ? (2684354560u - static_cast<u32>(m)) << 1 : static_cast<u32>(maximum(m - (1 << 29), 0)) << 1;
        pw_.retarget(static_cast<i32>(clampu(pw, 1u << 30, 2104533975u)), !primed_);
        // max(|morph - 0.5| - 0.3, 0) * 5.
        const i32 sub = absolute(m - kOne30) - 644245094;
        sub_gain_target_ = sub <= 0 ? 0 : sub >= 429496730 ? kOne31 : sub * 5;
        // Cutoff (timbre - 0.2) * 120 semitones from the note.
        cutoff_ratio_ = transposition(mul(c.timbre, 120 << 16) - (24 << 16));
        // 1 - (harmonics - 0.4) * 4 within 0..1.
        const i32 above = h - 858993459;
        stage2_gain_target_ = above <= 0 ? kOne31 : above >= 536870912 ? 0 : kOne31 - above * 4;
        // Resonance 2.667 max(|harmonics - 0.5| - 0.125, 0), up to 1.000125; Q30.
        const i32 away = maximum(absolute(h - kOne30) - (1 << 28), 0);
        const i32 resonance = mul(away, 1431834722) * 2;  // 2.667 / 4, Q31
        const i32 resonance_sqr = mul(resonance, resonance) * 2;
        const i32 resonance_4 = mul(resonance_sqr, resonance_sqr) * 2;
        q_target_ = mul(resonance_4, 1610612736) * 2;  // 48 resonance^4, Q25
        // Drive (harmonics - 0.7) + 0.85 within 0.7 - 0.3 resonance^2 .. 1.
        const i32 floor = 1503238554 - mul(resonance_sqr, 644245094) * 2;  // Q31
        gain_target_ = clamp(h > 1825361100 ? kOne31 : h + 322122547, floor, kOne31);
        primed_ = true;
    }

    // AUX, the high-pass, comes from the first stage; the second stage and
    // OUT's clipping are skipped while only AUX is heard.
    void render(unsigned chunk, u32 f0, i32* out, i32* aux, bool want_out, bool want_aux) {
        oscillator_.render(0, f0, pw_.pulse_width(chunk), shape_, out);
        const u32 sub_frequency = static_cast<u32>(mul(static_cast<i32>(f0 >> 1), 1075889308)) << 1;  // f0 * 0.501
        const bool sub = sub_gain_ != 0 || sub_gain_target_ != 0;  // the sub joins the input
        if (sub) {
            sub_oscillator_.render(0, sub_frequency, kHalfCycle, kOne31, aux);
        } else {
            sub_oscillator_.skip(sub_frequency, kOne31);  // silent while MORPH is within 0.2..0.8
        }

        // Plaits interpolates the cutoff before limiting it to 0.25 cycles:
        // the ramp is Q31, unlimited up to a cycle.
        const i32 cutoff_target = static_cast<i32>(transpose(f0 >> 1, cutoff_ratio_, static_cast<u32>(kOne31)));
        vcfpd::Glide sub_gain(&sub_gain_, sub_gain_target_), cutoff(&cutoff_, cutoff_target);
        vcfpd::Glide stage2_gain(&stage2_gain_, stage2_gain_target_), q(&q_, q_target_), gain(&gain_, gain_target_);
        // While the cutoff and the resonance hold, so do the coefficients;
        // while the resonance holds, so do its reciprocals.
        const bool resonating = q.moving(), sweeping = resonating || cutoff.moving();
        // Set only when they change: the two reciprocals, and the filters' own.
        const bool new_resonance = !resonating && q.ramp.value != held_q_;
        if (new_resonance) {
            set_resonance(q.ramp.value);
            held_q_ = q.ramp.value;
        }
        if (!sweeping && (new_resonance || cutoff.ramp.value != held_cutoff_)) {
            set_cutoff(cutoff.ramp.value);
            held_cutoff_ = cutoff.ramp.value;
        }
        if (resonating) held_q_ = -1;
        if (sweeping) held_cutoff_ = -1;
        // While everything rests and only OUT is heard: drive and stage two's gain held.
        if (!sweeping && !sub && want_out && !want_aux && stage2_gain.ramp.step == 0 && gain.ramp.step == 0) {
            const i32 stage2 = stage2_gain.ramp.value, drive = gain.ramp.value;
            for (unsigned i = 0; i < kChunk; ++i) {
                const i32 input = vcfpd::soft_clip(mul(out[i], drive) >> 6);  // Q29 to Q23
                i32 lp, hp;
                svf_[0].process(input >> 6, coefficients_[0], lp, hp);
                const i32 l = vcfpd::soft_clip(mul(lp, drive));
                i32 lp2, hp2;
                svf_[1].process(l >> 6, coefficients_[1], lp2, hp2);
                out[i] = l + mul(vcfpd::soft_clip(lp2) - l, stage2);
                aux[i] = 0;
            }
            return;
        }
        for (unsigned i = 0; i < kChunk; ++i) {
            if (resonating) set_resonance(q.next());
            if (sweeping) set_cutoff(cutoff.next());
            const i32 stage2 = stage2_gain.next(), drive = gain.next();
            const i32 mix = sub ? out[i] + mul(aux[i], sub_gain.next()) : out[i];
            const i32 input = vcfpd::soft_clip(mul(mix, drive) >> 6);  // Q29 to Q23
            i32 lp, hp;
            svf_[0].process(input >> 6, coefficients_[0], lp, hp);
            if (want_out) {
                const i32 l = vcfpd::soft_clip(mul(lp, drive));
                i32 lp2, hp2;
                svf_[1].process(l >> 6, coefficients_[1], lp2, hp2);
                out[i] = l + mul(vcfpd::soft_clip(lp2) - l, stage2);
            } else {
                out[i] = 0;
            }
            aux[i] = want_aux ? vcfpd::soft_clip(mul(hp, drive)) : 0;
        }
    }

 private:
    // set_f_q<FREQUENCY_FAST>(min(cutoff, 0.25), 0.5 + q) for the first
    // stage, (min(cutoff, 0.25), 0.5 + 0.025 q) for the second: r = 1 /
    // resonance from q (Q25), then the rest from the cutoff (Q31 cycles).
    void set_resonance(i32 q) {
        r_[0] = vcfpd::inverse(static_cast<u32>((1 << 24) + q), 7);                 // Q25 to Q29
        r_[1] = vcfpd::inverse(static_cast<u32>((1 << 24) + mul(q, 53687091)), 7);  // 0.025 q
    }
    void set_cutoff(i32 cutoff) {
        const i32 g = vcfpd::tan_fast(minimum(cutoff, 1 << 29));
        const i32 g2 = mul(g, g) >> 2;
        coefficients_[0].set(g, g2, r_[0]);
        coefficients_[1].set(g, g2, r_[1]);
    }

    VariableShapeOscillator oscillator_, sub_oscillator_;
    vcfpd::Svf svf_[2];
    vcfpd::SvfCoefficients coefficients_[2];
    i32 r_[2];  // 1 / resonance, Q29
    // Plaits' interpolated parameters: Q31, the cutoff Q31 cycles, q Q25.
    i32 sub_gain_, cutoff_, stage2_gain_, q_, gain_;
    i32 held_q_, held_cutoff_;  // what the coefficients hold for
    bool primed_;
    // Per block.
    BlockRamp pw_;
    i32 shape_, sub_gain_target_, stage2_gain_target_, q_target_, gain_target_;
    Transposition cutoff_ratio_;
};
}  // namespace weave
