#pragma once
// Plaits' ModalEngine (plaits/dsp/engine/modal_engine.cc) with its ModalVoice
// and Resonator (plaits/dsp/physical_modelling/modal_voice.cc,
// resonator.cc), in fixed point.
#include "physical_dsp.h"

namespace weave {
// Plaits' ModalEngine, "modal resonator": 24 band-pass modes struck by a
// low-passed impulse. HARMONICS: structure, the partials' stretch, from
// compressed (below a quarter) through harmonic to widely stretched bells
// and plates; Plaits follows the knob with a one-pole of 0.01 a chunk, so
// each note glides there from 0 over about 40 ms. TIMBRE: brightness, of the
// impulse and of the upper modes' decay. MORPH: damping, the modes'
// resonance from about 3,000 to 5 million (decays of tens of seconds). AUX:
// the impulse alone. Accent (0.8) brightens and lengthens both.
//
// Each mode is stmlib's state-variable filter in physical::Svf's form, its
// state Q28: Plaits' longest decays (resonance in the millions) keep
// their pitch and decay. The modes' sum is Q27 until it leaves as Q29.
// Plaits runs every mode always; here a group of four whose states have
// fallen below 2^-16 (-96 dB) with no input is silent from then on (Weave
// triggers once a note), and the coefficients are computed only when the
// note, structure, brightness or damping moved.
class ModalEngine {
 public:
    static const bool kPorted = true;

    // settle: start the smoothed controls at their first values, as a
    // running Plaits holds them, rather than gliding up from 0 at every note
    // (the comparison with upstream, which starts its engines fresh, does not).
    void init(bool settle) {
        settle_ = settle;
        harmonics_lp_ = 0;
        excitation_.set(0, 0);
        excitation_.reset();
        for (unsigned k = 0; k < kModes; ++k) {
            modes_[k].set(0, 0);
            modes_[k].reset();
            gain_[k] = 0;
        }
        for (unsigned b = 0; b < kBatches; ++b) ringing_[b] = true;
        exciting_ = true;
        tuned_ = false;
        trigger_ = 0;
        harmonics_ = brightness_ = damping_ = amplitude_ = 0;
        excitation_shift_ = q_sqrt_ = transposition(0);
        shift_ = 0;
        held_.init();
    }

    void prepare(const Controls& c, u32) {
        trigger_ = c.trigger;
        shift_ = c.rate_shift;
        if (held_.same(c, 0)) return;
        harmonics_ = c.harmonics;
        if (settle_) {
            harmonics_lp_ = harmonics_;
            settle_ = false;
        }
        // ModalVoice: accent brightens and damps less.
        const i32 accent = c.accent >> 2;  // 0.25 accent
        brightness_ = c.timbre + mul(accent, kOne31 - c.timbre);
        damping_ = c.morph + mul(accent, kOne31 - c.morph);
        // The impulse's low-pass: an octave above the note, moved by
        // brightness over five octaves, Q 1.5.
        const i32 b = brightness_;
        const i32 bend = b + mul(b, kOne31 - b) - kOne30;  // b (2 - b) - 0.5
        excitation_shift_ = transposition(mul(bend, 60 << 16) + (12 << 16));
        amplitude_ = mul(257698038 + mul(171798692, c.accent), kOne31 - (damping_ >> 1));  // (0.12 + 0.08 accent) (1 - damping / 2)
        q_sqrt_ = transposition(mul(damping_, 5223219));  // 79.7 damping semitones
    }

    // OUT rings from the impulse AUX holds: both are always computed.
    void render(unsigned chunk, u32 f0, i32* out, i32* aux, bool, bool) {
        harmonics_lp_ += mul(harmonics_ - harmonics_lp_, 21474836);  // ONE_POLE 0.01, once a render
        if (shift_) harmonics_lp_ += mul(harmonics_ - harmonics_lp_, 21474836);  // a chunk lasts twice as long
        const bool trigger = chunk == 0 && (trigger_ & kTriggerRisingEdge);
        if (trigger) {  // every mode rings again, and is tuned
            for (unsigned b = 0; b < kBatches; ++b) ringing_[b] = true;
            exciting_ = true;
            tuned_ = false;
        }
        i32 temp[kChunk];
        const bool input = excite(trigger, f0, temp);
        for (unsigned i = 0; i < kChunk; ++i) aux[i] = temp[i] * 2;
        if (!tuned_ || f0 != tuned_f0_ || harmonics_lp_ != tuned_structure_ || brightness_ != tuned_brightness_ ||
            damping_ != tuned_damping_) {
            tune(f0);
            tuned_ = true;
            tuned_f0_ = f0;
            tuned_structure_ = harmonics_lp_;
            tuned_brightness_ = brightness_;
            tuned_damping_ = damping_;
        }
        resonate(temp, input, out);
    }

 private:
    static const unsigned kModes = 24, kBatch = 4, kBatches = kModes / kBatch;
    static const i32 kSilent = 1 << 12;  // Q28: -96 dB, above the modes' rounding limit cycles

    static bool silent(const physical::Svf& f) { return absolute(f.s1) < kSilent && absolute(f.s2) < kSilent; }

    // ModalVoice::Render: an impulse of amplitude 2^(2 cutoff^2) / cutoff,
    // low-passed at the cutoff. The impulse can reach thousands; it enters
    // the filter as g times itself, amplitude 2^(2 cutoff^2) tan(pi c) / c,
    // which stays below 2.5. Q28; whether any of it is not zero.
    bool excite(bool trigger, u32 f0, i32* temp) {
        if (!exciting_) {
            for (unsigned i = 0; i < kChunk; ++i) temp[i] = 0;
            return false;
        }
        const u32 cutoff = physical::cutoff(f0, excitation_shift_, 2143188736u);  // below 0.499
        const i32 ratio = physical::tan_fast_ratio(cutoff);
        excitation_.set(physical::tan_of(cutoff, ratio), 1431655765u);    // 1 / 1.5
        i32 gx = 0;
        if (trigger) {
            const u32 c2 = static_cast<u32>(wide(cutoff, cutoff) >> 32);
            const Transposition t = transposition(static_cast<i32>(wide(c2, 24u) >> 16));  // 24 cutoff^2 semitones, below an octave
            const i32 height = mul(amplitude_, t.mantissa);  // amplitude 2^(...), Q30
            gx = static_cast<i32>(wide(height, ratio) >> 27);
        }
        temp[0] = trigger ? excitation_.low_pass_impulse(gx) : excitation_.low_pass(0);
        for (unsigned i = 1; i < kChunk; ++i) temp[i] = excitation_.low_pass(0);
        if (!trigger && silent(excitation_)) {
            excitation_.reset();
            exciting_ = false;
        }
        return true;
    }

    // Resonator::Process's coefficients: the modes' frequencies stretched by
    // the structure's stiffness (the third partial kept in tune), their
    // resonance 500 2^(79.7 damping / 6) times f, falling by q_loss a mode.
    void tune(u32 f0) {
        const i32 structure = harmonics_lp_;
        // Interpolate(lut_stiffness, structure, 64), Q29.
        const u32 index = static_cast<u32>(structure) >> 25;
        const i32 low = kModalStiffness[index], high = kModalStiffness[index + 1];
        i32 stiffness = low + mul(high - low, (structure & 0x1ffffff) << 6);
        const i32 decay = stiffness < 0 ? 1997159793 : 2104533975;  // 0.93, 0.98
        // NthHarmonicCompensation(3, stiffness): f0 / (1 + s + s decay).
        const u32 third = (1u << 29) + static_cast<u32>(stiffness) + static_cast<u32>(mul(stiffness, decay));  // Q29, 0.88..4.96
        const unsigned third_shift = static_cast<unsigned>(clz32(third));
        const u32 f = static_cast<u32>(wide(f0, static_cast<u32>(physical::inverse(third << third_shift))) >> (32 - third_shift));
        // q = 500 q_sqrt^2 as a mantissa and an exponent: q_m / 2^32 times 2^q_e.
        u32 q_m = static_cast<u32>(wide(static_cast<u32>(q_sqrt_.mantissa), static_cast<u32>(q_sqrt_.mantissa)) >> 30);  // Q32
        q_m = static_cast<u32>(wide(q_m, 4194304000u) >> 32);  // 500 / 512
        // At half the rate a mode's f is twice as many cycles a sample; a
        // resonance of the same size needs half the q.
        i32 q_e = 2 * q_sqrt_.shift + 9 - static_cast<i32>(shift_);
        const unsigned q_shift = static_cast<unsigned>(clz32(q_m));
        q_m <<= q_shift;
        q_e -= static_cast<i32>(q_shift);
        // brightness (1 - 0.3 structure) (1 - 0.3 damping): q_loss = b (2 - b) 0.85 + 0.15.
        const i32 b = mul(mul(brightness_, kOne31 - mul(structure, 644245094)), kOne31 - mul(damping_, 644245094));
        const i32 q_loss = mul(b + mul(b, kOne31 - b), 1825361101) + 322122547;

        __INT64_TYPE__ stretch = 1 << 29;  // the stretch factor, Q29
        bool audible = false;  // in this group, at half the rate: below Nyquist
        for (unsigned k = 0; k < kModes; ++k) {
            // (k + 1) f0 times the stretch, below 0.499; Q32.
            const physical::u64 partial = wide(wide(f, static_cast<u32>(stretch >> 3)) >> 26, k + 1);
            const u32 mode_f = partial >= 2143188736u ? 2143188736u : static_cast<u32>(partial);
            audible = audible || partial < 2143188736u;
            if (k % kBatch == kBatch - 1) {
                if (shift_ && !audible) ringing_[k / kBatch] = false;
                audible = false;
            }
            if (ringing_[k / kBatch]) {
                // (1 - 2 f) at the full rate's f; at half the rate a mode past Nyquist is silent.
                const u32 fade_f = mode_f >> shift_;
                gain_[k] = shift_ && partial >= 2143188736u ? 0 : mul(kModalAmplitude[k], fade_f ? static_cast<i32>(0x80000000u - fade_f) : kOne31) >> 1;
                // r = 1 / (1 + f q), Q31; it sets only the decay, whose
                // precision needs no more than a coarse reciprocal.
                const i32 down = 32 - q_e;
                const physical::u64 fq = down >= 64 ? 0 : wide(mode_f, q_m) >> down;  // Q32
                const physical::u64 resonance = (static_cast<physical::u64>(1) << 32) + fq;
                // Normalised from its two words: no 64-bit shift by a variable count.
                const u32 high = static_cast<u32>(resonance >> 32), low = static_cast<u32>(resonance);
                const unsigned r_shift = static_cast<unsigned>(clz32(high));  // 10..31
                const u32 top = r_shift ? (high << r_shift) | (low >> (32 - r_shift)) : high;
                const u32 z = static_cast<u32>(physical::inverse(top, true));
                const physical::u64 r = r_shift == 31 ? static_cast<physical::u64>(z) << 1 : z >> (30 - r_shift);
                modes_[k].set(physical::tan_of(mode_f, physical::tan_fast_ratio(mode_f)), r);
            }
            // The next mode.
            stretch += stiffness;
            stiffness = mul(stiffness, decay);
            q_m = static_cast<u32>(wide(q_m, static_cast<u32>(q_loss)) >> 31);
            const unsigned shift = static_cast<unsigned>(clz32(q_m));
            q_m <<= shift;
            q_e -= static_cast<i32>(shift);
        }
    }

    // One sample of a band-pass mode (physical::Svf::band_pass, unbiased
    // likewise), times its gain: Q28 in, Q27 out.
    static i32 ring(i32& s1, i32& s2, i32 g, i32 gh, i32 c1, i32 gain, i32 in) {
        const i32 v = mul(gh, in - s2) - mul(c1, s1);
        const i32 bp = s1 + v;
        s1 = bp + v;
        s2 += mul(g, bp) * 16 + 8;
        return mul(gain, bp);
    }

    // The 24 band-passes, summed by their gains: Q28 in, Q29 out. Four
    // modes at a time, as Plaits batches them: their recursions are
    // independent, so a processor can overlap them.
    void resonate(const i32* in, bool input, i32* out) {
        i32 sum[kChunk];
        for (unsigned i = 0; i < kChunk; ++i) sum[i] = 0;
        for (unsigned k = 0; k < kModes; k += kBatch) {
            if (!ringing_[k / kBatch]) continue;
            physical::Svf* m = modes_ + k;
            const i32* gain = gain_ + k;
            i32 a1 = m[0].s1, a2 = m[0].s2, b1 = m[1].s1, b2 = m[1].s2;
            i32 c1 = m[2].s1, c2 = m[2].s2, d1 = m[3].s1, d2 = m[3].s2;
            for (unsigned i = 0; i < kChunk; ++i) {
                sum[i] += ring(a1, a2, m[0].g, m[0].gh, m[0].c1, gain[0], in[i]) +
                          ring(b1, b2, m[1].g, m[1].gh, m[1].c1, gain[1], in[i]) +
                          ring(c1, c2, m[2].g, m[2].gh, m[2].c1, gain[2], in[i]) +
                          ring(d1, d2, m[3].g, m[3].gh, m[3].c1, gain[3], in[i]);
            }
            m[0].s1 = a1, m[0].s2 = a2, m[1].s1 = b1, m[1].s2 = b2;
            m[2].s1 = c1, m[2].s2 = c2, m[3].s1 = d1, m[3].s2 = d2;
            if (!input && silent(m[0]) && silent(m[1]) && silent(m[2]) && silent(m[3])) {
                for (unsigned j = 0; j < kBatch; ++j) m[j].reset();
                ringing_[k / kBatch] = false;
            }
        }
        for (unsigned i = 0; i < kChunk; ++i) out[i] = clamp(sum[i], -(1 << 29), (1 << 29) - 1) * 4;
    }

    i32 harmonics_lp_;  // Q31
    bool settle_;
    physical::Svf excitation_;
    physical::Svf modes_[kModes];
    i32 gain_[kModes];  // Q30
    bool ringing_[kBatches], exciting_;
    bool tuned_;  // the coefficients' inputs
    u32 tuned_f0_;
    i32 tuned_structure_, tuned_brightness_, tuned_damping_;
    // Per block.
    u32 trigger_;
    i32 harmonics_, brightness_, damping_, amplitude_;
    Transposition excitation_shift_, q_sqrt_;
    u32 shift_;  // Controls' rate_shift
    HeldControls held_;
};
}  // namespace weave
