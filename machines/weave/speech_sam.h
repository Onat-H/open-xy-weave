#pragma once
// Plaits' SAMSpeechSynth (plaits/dsp/speech/sam_speech_synth.cc) in fixed
// point: three formant sines, restarted by a glottal pulse and faded by its
// ramp, as Software Automatic Mouth renders them.
#include "fixed.h"

namespace weave {
namespace speech {
using opxy::u8;

// Plaits' SAMSpeechSynth: MORPH picks the vowel, TIMBRE shifts the formants
// up by up to 3.5 times. Its consonant on a trigger needs Plaits'
// TRIGGER_RISING_EDGE alone, which a patched trigger never sends, so Weave
// leaves it out with its eight consonants. Excitation and output Q27.
class SamSynth {
 public:
    void init() {
        phase_ = 0;
        frequency_ = 0;
        pulse_next_sample_ = 0;
        pulse_lp_ = 0;
        for (int i = 0; i < kFormants; ++i) {
            formant_phase_[i] = formant_frequency_[i] = 0;
            formant_amplitude_[i] = 0;
        }
        edge_.init();
    }

    // InterpolatePhonemeData for a block: vowel (MORPH) and formant shift (TIMBRE), Q31.
    void prepare(i32 vowel, i32 formant_shift) {
        // Plaits' vowels: each formant's frequency (in 8 Hz steps before the
        // shift) and amplitude (an index into the table below).
        static const u8 kFrequency[kVowels][kFormants] = {
            {60, 90, 200}, {40, 114, 139}, {33, 155, 209}, {22, 189, 247}, {51, 99, 195},
            {29, 65, 180}, {13, 103, 182}, {20, 114, 213}, {13, 164, 222}};
        static const u8 kAmplitude[kVowels][kFormants] = {
            {15, 13, 1}, {13, 12, 6}, {14, 12, 7}, {13, 10, 8}, {15, 12, 1},
            {13, 8, 0}, {12, 3, 0}, {15, 3, 0}, {7, 3, 14}};
        // formant_amplitude_lut, Q31.
        static const i32 kLevel[16] = {
            67108864, 80665904, 96961696, 116549496, 140094352, 168395616, 202414208, 243305088,
            292456576, 351537408, 422553536, 507916032, 610523072, 733858432, 882109440, 1060309504};
        const i32 phoneme = mul(vowel, 2147456804);  // vowel (9 - 1.0001), Q28
        const int index = phoneme >> 28;
        const i32 fraction = (phoneme & ((1 << 28) - 1)) << 3;  // Q31
        const u32 shift = (1u << 28) + static_cast<u32>(mul(formant_shift, 671088640));  // 1 + 2.5 shift, Q28
        for (int i = 0; i < kFormants; ++i) {
            const i32 f1 = kFrequency[index][i] * 65536, f2 = kFrequency[index + 1][i] * 65536;
            const u32 f = static_cast<u32>(f1 + mul(f2 - f1, fraction));  // Q16
            // f 8 shift Hz as a Q32 increment: f shift 8 2^32 / 44100.
            const i64 hz = (static_cast<i64>(f) * shift) >> 20;  // f shift, Q24
            formant_frequency_[i] = static_cast<u32>((hz * 199457892) >> 32);  // times 8 2^32 / 44100 (Q8)
            const i32 a1 = kLevel[kAmplitude[index][i]], a2 = kLevel[kAmplitude[index + 1][i]];
            formant_amplitude_[i] = a1 + mul(a2 - a1, fraction);
        }
    }

    // One chunk at frequency (Q32, at most 0.0625). The excitation is AUX, the output OUT.
    void render(u32 frequency, i32* excitation, i32* output, bool want_output) {
        if (frequency >= kMaxPitch) frequency = kMaxPitch;
        edge_.prepare(frequency_, frequency);
        Ramp fm(static_cast<i32>(frequency_), static_cast<i32>(frequency));
        i32 pulse_next_sample = pulse_next_sample_;
        for (unsigned i = 0; i < kChunk; ++i) {
            i32 pulse_this_sample = pulse_next_sample;  // Q30
            pulse_next_sample = 0;
            const u32 f = static_cast<u32>(fm.next());
            const u32 previous = phase_;
            phase_ += f;
            if (phase_ < previous) {
                const i32 t = edge_.at(phase_, f);
                for (int k = 0; k < kFormants; ++k)
                    formant_phase_[k] = static_cast<u32>(mul(static_cast<i32>(formant_frequency_[k]), t));
                pulse_this_sample -= this_blep(t) >> 1;
                pulse_next_sample -= next_blep(t) >> 1;
            } else {
                for (int k = 0; k < kFormants; ++k) formant_phase_[k] += formant_frequency_[k];
            }
            pulse_next_sample += static_cast<i32>(phase_ >> 2);
            const i32 d = pulse_this_sample - (1 << 29) - pulse_lp_;  // Q30
            pulse_lp_ += mul(f >= kMaxPitch ? kOne31 : static_cast<i32>(f << 3), d);  // min(16 f, 1)
            excitation[i] = d >> 3;
            if (want_output) {
                // SineRaw: the table without interpolation.
                i32 s = mul(kSine[formant_phase_[0] >> 23], formant_amplitude_[0]);
                s += mul(kSine[formant_phase_[1] >> 23], formant_amplitude_[1]);
                s += mul(kSine[formant_phase_[2] >> 23], formant_amplitude_[2]);
                s -= mul(s, static_cast<i32>(phase_ >> 1));  // s (1 - phase), Q30
                output[i] = s >> 3;
            } else {
                output[i] = 0;
            }
        }
        frequency_ = static_cast<u32>(fm.value);
        pulse_next_sample_ = pulse_next_sample;
    }

 private:
    static const int kFormants = 3;
    static const int kVowels = 9;
    static const u32 kMaxPitch = 1u << 28;  // 0.0625

    u32 phase_, frequency_;
    i32 pulse_next_sample_, pulse_lp_;  // Q30
    u32 formant_phase_[kFormants];
    EdgeTimer edge_;
    // Per block.
    u32 formant_frequency_[kFormants];
    i32 formant_amplitude_[kFormants];  // Q31
};
}  // namespace speech
}  // namespace weave
