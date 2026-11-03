#pragma once
// Plaits' NaiveSpeechSynth (plaits/dsp/speech/naive_speech_synth.cc) in fixed
// point: an impulse train, coloured by a band-pass, through five formant
// band-passes tuned from a table of phonemes and vocal registers.
#include "fixed.h"

namespace weave {
namespace speech {
using opxy::u8;

// stmlib's Svf coefficients for its band-pass, the frequency set
// FREQUENCY_DIRTY: g = tan(pi f) and, with r = 1 / resonance,
// h = 1 / (1 + r g + g^2). Svf's band-pass g hp + s1, with
// hp = h (in - (r + g) s1 - s2), equals g h (in - s2) + h s1: the same
// filter with a multiply fewer.
struct SvfTuning {
    i32 g, gh, h;  // Q31
};

// f in Q32 cycles a sample (below 0.25), r Q29. One reciprocal.
inline SvfTuning svf_tuning(u32 f, i32 r) {
    SvfTuning t;
    const i32 f31 = static_cast<i32>(f >> 1);
    const i32 k = 1686629713 + mul(mul(f31, f31), 1554790336) * 4;  // pi + 0.3736 pi^3 f^2, Q29
    t.g = mul(f31, k) * 4;
    const u32 d = (1u << 30) + static_cast<u32>(mul(r, t.g) * 2) + static_cast<u32>(mul(t.g, t.g) >> 1);  // Q30
    const i32 half = over(1u << 30, reciprocal(d));  // h, Q30
    t.h = half >= kOne30 ? kOne31 : half * 2;
    t.gh = mul(t.g, t.h);
    return t;
}

// stmlib's Svf as a band-pass. Input, output and states share one format;
// the formants use Q27, where they ring to about 7.5 at a resonance.
struct BandPass {
    i32 state_1, state_2;

    void init() { state_1 = state_2 = 0; }
    i32 process(i32 in, const SvfTuning& t) {
        const i32 bp = mul(t.gh, in - state_2) + mul(t.h, state_1);
        state_1 = bp + (bp - state_1);   // g hp + bp
        const i32 lp = mul(t.g, bp) + state_2;
        state_2 = lp + (lp - state_2);   // g bp + lp
        return bp;
    }
};

// Plaits' Oscillator with OSCILLATOR_SHAPE_IMPULSE_TRAIN: a band-limited saw,
// differenced and low-passed, times 4. Q28 out (it starts at 3).
class ImpulseTrain {
 public:
    void init() {
        phase_ = kHalfCycle;
        next_sample_ = 0;
        lp_ = kOne30;
        hp_ = 0;
        frequency_ = 4294967;  // 0.001
        edge_.init();
    }

    void render(u32 frequency, i32* out) {
        frequency = clampu(frequency, kMinFrequency, kMaxFrequency);
        edge_.prepare(frequency_, frequency);
        Ramp fm(static_cast<i32>(frequency_), static_cast<i32>(frequency));
        i32 next_sample = next_sample_;
        for (unsigned i = 0; i < kChunk; ++i) {
            i32 this_sample = next_sample;  // the saw, Q30
            next_sample = 0;
            const u32 f = static_cast<u32>(fm.next());
            const u32 previous = phase_;
            phase_ += f;
            if (phase_ < previous) {
                const i32 t = edge_.at(phase_, f);
                this_sample -= this_blep(t) >> 1;
                next_sample -= next_blep(t) >> 1;
            }
            next_sample += static_cast<i32>(phase_ >> 2);
            lp_ += (hp_ - this_sample - lp_) >> 2;
            hp_ = this_sample;
            out[i] = lp_;  // 4 lp, Q28
        }
        frequency_ = static_cast<u32>(fm.value);
        next_sample_ = next_sample;
    }

 private:
    u32 phase_;
    i32 next_sample_, lp_, hp_;  // Q30
    u32 frequency_;
    EdgeTimer edge_;
};

// Plaits' NaiveSpeechSynth: MORPH picks the phoneme, TIMBRE the register.
// Its click on a trigger needs Plaits' TRIGGER_RISING_EDGE alone, which a
// patched trigger never sends (its edge comes with TRIGGER_HIGH), so Weave
// leaves it out. Excitation and output Q27.
class NaiveSynth {
 public:
    void init() {
        pulse_.init();
        for (int i = 0; i < kFormants; ++i) {
            filter_[i].init();
            tuning_[i] = svf_tuning(42949673, 5368709);  // Svf::Init: 0.01, resonance 100
            amplitude_[i] = 0;
        }
        coloration_.init();
    }

    // The formants for a block, phoneme (MORPH) and vocal register (TIMBRE) Q31.
    void prepare(i32 phoneme, i32 vocal_register) {
        static const u8 kFrequency[5][5][5] = {
            {{74, 83, 97, 98, 100}, {75, 84, 100, 101, 103}, {76, 85, 100, 102, 104}, {79, 85, 101, 104, 110}, {79, 85, 101, 106, 110}},
            {{67, 91, 98, 101, 102}, {67, 92, 99, 103, 105}, {69, 93, 100, 102, 103}, {67, 91, 100, 103, 110}, {65, 95, 101, 105, 110}},
            {{59, 92, 99, 102, 104}, {61, 94, 101, 103, 105}, {60, 93, 101, 104, 105}, {65, 92, 100, 105, 110}, {60, 96, 101, 106, 110}},
            {{67, 78, 98, 99, 101}, {67, 79, 99, 101, 102}, {68, 79, 100, 102, 103}, {69, 79, 101, 104, 110}, {69, 79, 101, 106, 110}},
            {{65, 74, 98, 100, 101}, {65, 74, 100, 101, 103}, {66, 75, 100, 102, 104}, {63, 77, 99, 104, 110}, {63, 77, 100, 106, 110}}};
        static const u8 kAmplitude[5][5][5] = {
            {{255, 114, 90, 90, 25}, {255, 128, 114, 101, 20}, {255, 128, 18, 16, 3}, {255, 161, 25, 4, 0}, {255, 128, 6, 25, 0}},
            {{255, 64, 90, 64, 32}, {255, 51, 64, 51, 25}, {255, 51, 32, 25, 25}, {255, 16, 8, 4, 0}, {255, 25, 45, 2, 0}},
            {{255, 8, 40, 20, 10}, {255, 45, 32, 25, 8}, {255, 16, 16, 4, 4}, {255, 25, 8, 4, 0}, {255, 64, 12, 12, 1}},
            {{255, 72, 22, 25, 2}, {255, 80, 64, 64, 12}, {255, 80, 12, 20, 5}, {255, 90, 40, 10, 0}, {255, 72, 20, 20, 0}},
            {{255, 25, 6, 10, 4}, {255, 25, 36, 51, 12}, {255, 25, 18, 8, 5}, {255, 64, 8, 2, 0}, {255, 40, 4, 2, 0}}};
        // phoneme and register (4 - 1.001), Q28.
        const i32 p = mul(phoneme, 1073473389), r = mul(vocal_register, 1073473389);
        const int pi = p >> 28, ri = r >> 28;
        const i32 pf = (p & ((1 << 28) - 1)) << 3, rf = (r & ((1 << 28) - 1)) << 3;  // Q31
        for (int i = 0; i < kFormants; ++i) {
            // Plaits caps the formant at 160 semitones; the table stops at 110.
            const i32 f = blend(kFrequency, pi, ri, i, pf, rf);
            amplitude_[i] = blend(kAmplitude, pi, ri, i, pf, rf) * 128;  // / 256, Q31
            tuning_[i] = svf_tuning(transpose(kA0, transposition(f - 33 * 65536)), 26843546);  // a0 2^((f - 33) / 12), resonance 20
        }
    }

    // One chunk at frequency (Q32). The output, OUT, needs the excitation, AUX.
    void render(u32 frequency, i32* excitation, i32* output, bool want_output) {
        // pulse_coloration_: 800 Hz, resonance 0.5.
        static const SvfTuning kColoration = {122534334, 109662699, 1921900951};
        i32 pulse[kChunk];
        pulse_.render(frequency, pulse);
        for (unsigned i = 0; i < kChunk; ++i) excitation[i] = coloration_.process(pulse[i], kColoration) * 2;  // 4 bp, Q28 to Q27
        if (!want_output) {
            for (unsigned i = 0; i < kChunk; ++i) output[i] = 0;
            return;
        }
        // The five formants side by side, each sample.
        for (unsigned i = 0; i < kChunk; ++i) {
            const i32 x = excitation[i];
            i32 sum = 0;
            for (int k = 0; k < kFormants; ++k) sum += mul(amplitude_[k], filter_[k].process(x, tuning_[k]));
            output[i] = sum;
        }
    }

 private:
    static const int kFormants = 5;

    // A table entry interpolated across registers, then phonemes, as Plaits
    // does; Q16.
    static i32 blend(const u8 (*table)[5][5], int pi, int ri, int i, i32 pf, i32 rf) {
        const i32 p0r0 = table[pi][ri][i] * 65536, p0r1 = table[pi][ri + 1][i] * 65536;
        const i32 p1r0 = table[pi + 1][ri][i] * 65536, p1r1 = table[pi + 1][ri + 1][i] * 65536;
        const i32 p0 = p0r0 + mul(p0r1 - p0r0, rf), p1 = p1r0 + mul(p1r1 - p1r0, rf);
        return p0 + mul(p1 - p0, pf);
    }

    ImpulseTrain pulse_;
    BandPass filter_[kFormants];
    BandPass coloration_;  // Q28
    // Per block.
    SvfTuning tuning_[kFormants];
    i32 amplitude_[kFormants];  // Q31
};
}  // namespace speech
}  // namespace weave
