#pragma once
// Plaits' StringSynthOscillator (plaits/dsp/oscillator/string_synth_oscillator.h)
// and the WavetableOscillator<128, 15> of
// plaits/dsp/oscillator/wavetable_oscillator.h the chord engine reads its
// waves with, in fixed point. Both add into their output, as Plaits' do.
#include "chords_bank.h"

namespace weave {
namespace chords {
// Plaits' StringSynthOscillator, a divide-down organ: saws at 8', 4', 2' and
// 1' from one phase, mixed so that pairs of them make the squares (square
// 16' = 2 saw 16' - saw 8'), each edge band-limited by polyBLEP. Plaits'
// phase counts 1' cycles from 0 to 8; here it is the 8' saw's Q32 phase,
// whose top three bits are Plaits' segment.
class StringSynthOscillator {
 public:
    void init() {
        phase_ = 0;
        next_sample_ = 0;
        segment_ = 0;
        frequency_ = 536871;  // Plaits' 0.001 a sample in 1' cycles
        for (unsigned k = 0; k < 4; ++k) gain_[k] = target_[k] = 0;
        revision_ = 0;  // an engine's registrations count from 1
        held_gain_ = 0;
        held_shift_ = 0;
        edge_.init();
    }

    // frequency: the 8' saw's, Q32; registration: 6 footage amplitudes, Q29,
    // and revision, which the engine changes with them; gain Q31, at most
    // 0.25. Adds 2 x the mix to out, Q29.
    void render(u32 frequency, const i32* registration, u32 revision, i32 gain, i32* out) {
        // Above 0.5 cycles a sample at 1', Plaits halves the oscillator and
        // moves each footage up a slot pair, an octave, per halving: the same
        // pitches, without the highest footages.
        unsigned shift = 0;
        while (frequency > (1u << 28)) {
            shift += 2;
            frequency >>= 1;
        }
        if (shift >= 8) return;  // too high: Plaits leaves the voice as it is
        // Saw gains, Q31: the squares as differences of saws an octave apart;
        // they hold with the registration, the gain and the shift.
        if (revision != revision_ || gain != held_gain_ || shift != held_shift_) {
            i32 r[7];
            for (unsigned k = 0; k < 7; ++k) r[k] = k < shift || k - shift >= kFootages ? 0 : registration[k - shift];
            target_[0] = mul(r[0] + 2 * r[1], gain) * 4;
            target_[1] = mul(r[2] - r[1] + 2 * r[3], gain) * 4;
            target_[2] = mul(r[4] - r[3] + 2 * r[5], gain) * 4;
            target_[3] = mul(r[6] - r[5], gain) * 4;
            revision_ = revision;
            held_gain_ = gain;
            held_shift_ = shift;
        }
        edge_.prepare(frequency_, frequency);
        if (frequency == frequency_ && target_[0] == gain_[0] && target_[1] == gain_[1] && target_[2] == gain_[2] &&
            target_[3] == gain_[3]) {
            run<true>(Held(static_cast<i32>(frequency)), Held(gain_[0]), Held(gain_[1]), Held(gain_[2]), Held(gain_[3]), out);
        } else {
            run<false>(Ramp(static_cast<i32>(frequency_), static_cast<i32>(frequency)), Ramp(gain_[0], target_[0]),
                       Ramp(gain_[1], target_[1]), Ramp(gain_[2], target_[2]), Ramp(gain_[3], target_[3]), out);
        }
        // Each interpolation lands on its target, as Plaits' float ones do.
        frequency_ = frequency;
        for (unsigned k = 0; k < 4; ++k) gain_[k] = target_[k];
    }

 private:
    // A saw of a Q32 phase, -0.5..0.5, Q31.
    static i32 saw(u32 phase) { return static_cast<i32>(phase - kHalfCycle) >> 1; }

    // The chunk's samples, with the frequency and the saw gains ramping, or
    // (kHeld) holding.
    template <bool kHeld, class R>
    void run(R fm, R g8, R g4, R g2, R g1, i32* out) {
        u32 phase = phase_, segment = segment_;
        i32 next_sample = next_sample_;
        for (unsigned i = 0; i < kChunk; ++i) {
            i32 this_sample = next_sample;
            next_sample = 0;
            const u32 f = static_cast<u32>(fm.next());
            const i32 s8 = g8.next(), s4 = g4.next(), s2 = g2.next(), s1 = g1.next();
            const u32 previous = phase;
            phase += f;
            const u32 next_segment = phase >> 29;
            if (next_segment != segment) {
                // The saws restarting at this 1' boundary: 8' at the wrap,
                // 4' every fourth, 2' every second, 1' at each.
                i32 discontinuity = -s1;
                if (phase < previous) discontinuity -= s8;
                if ((next_segment & 3) == 0) discontinuity -= s4;
                if ((next_segment & 1) == 0) discontinuity -= s2;
                if (discontinuity != 0) {
                    const i32 t = kHeld ? edge_.held_at(phase & 0x1fffffffu) : edge_.at(phase & 0x1fffffffu, f);
                    this_sample += mul(discontinuity, this_blep(t));
                    next_sample += mul(discontinuity, next_blep(t));
                }
            }
            segment = next_segment;
            next_sample += mul(saw(phase), s8) + mul(saw(phase << 1), s4) + mul(saw(phase << 2), s2) + mul(saw(phase << 3), s1);
            out[i] = add_saturating(out[i], this_sample >> 1);
        }
        phase_ = phase;
        segment_ = segment;
        next_sample_ = next_sample;
    }

    u32 phase_;           // 8' cycles, Q32
    i32 next_sample_;     // Q31
    u32 segment_;         // Plaits' 1' segment, 0..7
    u32 frequency_;       // 8' cycles a sample, Q32
    i32 gain_[4];         // the 8', 4', 2' and 1' saws', Q31
    i32 target_[4];       // the saw gains of the registration, gain and shift held
    u32 revision_;
    i32 held_gain_;
    unsigned held_shift_;
    EdgeTimer edge_;
};

// Plaits' WavetableOscillator<128, 15> as the chord engine uses it: 15 of
// Plaits' integrated waves (kChordWaves), each of 128 samples, read with
// linear interpolation (InterpolateWave), blended by waveform, then
// differentiated and low-passed at 128 f0. Its amplitude includes the
// derivative's 1 / (131072 f0) scaling, as a Q31 mantissa and an exponent
// recomputed when the frequency changes; like Plaits, it interpolates the
// scaled amplitude, not the frequency within it.
class WavetableOscillator {
 public:
    void init() {
        phase_ = 0;
        frequency_ = 0;
        mantissa_ = 0;
        exponent_ = 0;
        waveform_ = 0;
        lp_ = 0;
        differentiator_ = 0;
        previous_ = 0;
        scale_ = reciprocal(kMaxFrequency);
    }

    // frequency Q32; amplitude Q31; waveform Q31 (0..1 across the waves).
    // Adds to out, Q29.
    void render(u32 frequency, i32 amplitude, i32 waveform, i32* out) {
        frequency = clampu(frequency, kLowest, kMaxFrequency);
        // amplitude (1 - 2 f) / (131072 f) brings Q13 differences to Q29 as
        // amplitude (1 - 2 f) 2^31 / F: a mantissa times 2^exponent.
        if (frequency != scale_.value) scale_ = reciprocal(frequency);
        const i32 mantissa = mul(mul(amplitude, kOne31 - static_cast<i32>(frequency)), scale_.scale);
        const u32 exponent = scale_.shift;
        const u32 e = exponent > exponent_ ? exponent : exponent_;
        Ramp gain(mantissa_ >> (e - exponent_), mantissa >> (e - exponent));
        Ramp fm(static_cast<i32>(frequency_), static_cast<i32>(frequency));
        const i32 waveform_target = mul(waveform, kWaveforms);  // Q27, 0..13.9999
        u32 phase = phase_;
        i32 lp = lp_, differentiator = differentiator_, previous = previous_;
        if (frequency == frequency_ && mantissa == mantissa_ && exponent == exponent_ && waveform_target == waveform_) {
            // Everything holds: one cutoff, gain and pair of waves for the
            // chunk, and the second wave only while the blend needs it.
            const i32 cutoff = frequency >= (1u << 25) ? kOne31 : static_cast<i32>(frequency << 6);
            const i16* const a = kIntegratedWaves + kChordWaves[waveform_target >> 27];
            const i16* const b = kIntegratedWaves + kChordWaves[(waveform_target >> 27) + 1];
            const i32 blend = (waveform_target & ((1 << 27) - 1)) << 4;
            for (unsigned i = 0; i < kChunk; ++i) {
                phase += frequency;
                const u32 p = phase >> 25;
                const i32 pf = static_cast<i32>((phase << 7) >> 1);
                i32 s = lerp13(a, p, pf);
                if (blend) s += mul(lerp13(b, p, pf) - s, blend);
                differentiator += mul(s - previous - differentiator, cutoff);
                previous = s;
                lp += mul(differentiator - lp, cutoff);
                out[i] = add_saturating(out[i], shifted(mul(lp, mantissa), exponent));
            }
            phase_ = phase;
            lp_ = lp;
            differentiator_ = differentiator;
            previous_ = previous;
            return;
        }
        Ramp wave(waveform_, waveform_target);
        for (unsigned i = 0; i < kChunk; ++i) {
            const u32 f = static_cast<u32>(fm.next());
            const i32 cutoff = f >= (1u << 25) ? kOne31 : static_cast<i32>(f << 6);  // min(128 f, 1)
            phase += f;
            const i32 w = wave.next();
            const i16* const a = kIntegratedWaves + kChordWaves[w >> 27];
            const i16* const b = kIntegratedWaves + kChordWaves[(w >> 27) + 1];
            const u32 p = phase >> 25;
            const i32 pf = static_cast<i32>((phase << 7) >> 1);
            const i32 x0 = lerp13(a, p, pf), x1 = lerp13(b, p, pf);
            const i32 s = x0 + mul(x1 - x0, (w & ((1 << 27) - 1)) << 4);
            // Plaits' Differentiator, then a second one-pole at the same cutoff.
            differentiator += mul(s - previous - differentiator, cutoff);
            previous = s;
            lp += mul(differentiator - lp, cutoff);
            out[i] = add_saturating(out[i], shifted(mul(lp, gain.next()), e));
        }
        phase_ = phase;
        lp_ = lp;
        differentiator_ = differentiator;
        previous_ = previous;
        frequency_ = frequency;
        mantissa_ = mantissa;
        exponent_ = exponent;
        waveform_ = waveform_target;
    }

 private:
    static const u32 kLowest = 429;             // Plaits' 1e-7 a sample
    static const i32 kWaveforms = 1879034752;   // (15 - 1.0001) / 16, Q31

    // An int16 wave sample, linearly interpolated at a Q31 fraction, Q13:
    // the integrated waves' derivative across 32 samples (0.25 cycles a
    // sample) keeps within range.
    static i32 lerp13(const i16* table, u32 index, i32 fraction) {
        const i16* const at = table + index;
        const i32 a = at[0], b = at[1];
        return a * 8192 + mul((b - a) * 8192, fraction);
    }
    // x 2^e, saturating.
    static i32 shifted(i32 x, u32 e) {
        const i32 limit = kOne31 >> e;
        return x > limit ? kOne31 : x < -limit ? -kOne31 : x * (1 << e);
    }

    u32 phase_, frequency_;
    i32 mantissa_;      // the amplitude's, Q31
    u32 exponent_;
    i32 waveform_;      // Q27, 0..14
    i32 lp_, differentiator_, previous_;  // Q13
    Reciprocal scale_;  // of the frequency
};
}  // namespace chords
}  // namespace weave
