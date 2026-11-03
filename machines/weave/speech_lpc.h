#pragma once
// Plaits' LPC speech synthesis in fixed point: LPCSpeechSynth
// (plaits/dsp/speech/lpc_speech_synth.cc), LPCSpeechSynthController and its
// word bank (lpc_speech_synth_controller.cc), its phonemes
// (lpc_speech_synth_phonemes.cc) and words (lpc_speech_synth_words.cc, decoded
// into tables.h by tools/tables_speech.py). A ten-pole lattice filter, excited
// by a glottal pulse or noise, runs at a clock of its own and is played back
// as a band-limited staircase; its frames are scanned or replayed as words.
#include "fixed.h"

namespace weave {
namespace speech {
using opxy::u8;

const int kVowels = 5;     // kLPCSpeechSynthNumVowels
const int kConsonants = 10;
const int kPhonemes = kVowels + kConsonants;
const int kBanks = 5;      // LPC_SPEECH_SYNTH_NUM_WORD_BANKS
const int kPulseSize = 640;  // LUT_LPC_EXCITATION_PULSE_SIZE

// An LPC frame, Plaits' LPCSpeechSynth::Frame with its fields scaled. Weave's
// prosody amount is 0, so of the pitch period only its presence counts.
struct Frame {
    i32 energy;   // energy / 256, Q31
    bool voiced;  // period != 0
    i32 k[10];    // reflection coefficients, Q15
};

// Plaits' vowels and consonants (LPCSpeechSynthController::phonemes_) as it
// stores them: energy, period, k0 and k1 (/32768), k2 to k9 (/128).
inline Frame phoneme(int index) {
    static const i16 data[kPhonemes][12] = {
        {192, 80, -18368, 11584, 52, 29, 23, 14, -17, 79, 37, 4},
        {192, 80, -14528, 1536, 38, 29, 11, 14, -41, 79, 57, 4},
        {192, 80, 14528, 9216, 25, -54, -70, 36, 19, 79, 57, 22},
        {192, 80, -14528, -13440, 38, 57, 57, 14, -53, 7, 37, 77},
        {192, 80, -26368, 4160, 11, 15, -1, 36, -41, 31, 77, 22},
        {15, 0, 5184, 9216, -29, -12, 0, 0, 0, 0, 0, 0},
        {10, 0, 27968, 17856, 25, 43, -24, -20, -53, 55, -4, -51},
        {128, 160, 14528, -3712, -43, -26, -24, -20, -53, 55, -4, -51},
        {128, 160, 10048, 11584, -16, 15, 0, 0, 0, 0, 0, 0},
        {224, 100, 18368, -13440, -97, -26, -12, -53, -41, 7, 57, 32},
        {192, 80, -10048, 9216, -70, 15, 34, -20, -17, 31, -24, 22},
        {96, 160, -18368, 17856, -29, -12, -35, 3, -5, 7, 37, 22},
        {64, 80, -21632, -6272, -83, 29, 57, 3, -5, 7, 16, 32},
        {192, 80, 0, -1088, 11, -26, -24, -9, -5, 55, 37, 22},
        {64, 80, 21632, -17536, -97, 85, 57, -20, -17, 31, -4, 59}};
    const i16* p = data[index];
    Frame f;
    f.energy = p[0] << 23;
    f.voiced = p[1] != 0;
    f.k[0] = p[2];
    f.k[1] = p[3];
    for (int i = 2; i < 10; ++i) f.k[i] = p[i + 2] * 256;
    return f;
}

// A word bank frame, from its table codes (tools/tables_speech.py): energy
// and period as indices into Plaits' tables, each coefficient as its index + 1
// into kSpeechReflection's section, 0 while the word has not set it.
inline Frame word_frame(u32 index) {
    static const u8 offset[10] = {0, 33, 66, 83, 100, 117, 134, 151, 160, 169};
    const u32 a = kSpeechFrames[2 * index], b = kSpeechFrames[2 * index + 1];
    Frame f;
    f.energy = kSpeechEnergy[a & 15u] << 23;
    f.voiced = ((a >> 4) & 63u) != 0;
    const u32 codes[10] = {(a >> 10) & 63u, (a >> 16) & 63u, (a >> 22) & 31u, a >> 27,
                           b & 31u, (b >> 5) & 31u, (b >> 10) & 31u, (b >> 15) & 15u, (b >> 19) & 15u, (b >> 23) & 15u};
    for (int i = 0; i < 10; ++i) f.k[i] = kSpeechReflection[offset[i] + codes[i]];
    return f;
}

// x times a transposition's ratio, in full: transpose() drops a bit at 0
// semitones, which would move the LPC clock off Plaits' exact sixth.
inline i64 scaled(u32 x, const Transposition& t) {
    return (static_cast<i64>(x) * t.mantissa) >> (31 - t.shift);  // shift at most 11 within +-127 semitones
}

// Plaits' LPCSpeechSynth without prosody: the pitch comes from the note alone.
// Signals Q27: its lattice rings to about 5 before e[0]'s clamp at 2.
class LpcSynth {
 public:
    void init() {
        phase_ = 0;
        next_sample_ = 0;
        pulse_index_ = 0;
        noise_energy_ = 0;
        pulse_energy_ = 0;
        for (int i = 0; i < 10; ++i) k_[i] = s_[i] = 0;
    }

    // PlayFrame: a blended toward b by blend (Q31); with blend 0 only a counts.
    void play(const Frame& a, const Frame& b, i32 blend) {
        const i32 noise_a = a.voiced ? 0 : a.energy, noise_b = b.voiced ? 0 : b.energy;
        const i32 pulse_a = a.voiced ? a.energy : 0, pulse_b = b.voiced ? b.energy : 0;
        noise_energy_ = noise_a + mul(noise_b - noise_a, blend);
        pulse_energy_ = pulse_a + mul(pulse_b - pulse_a, blend);
        for (int i = 0; i < 10; ++i) k_[i] = (a.k[i] * 32768 + mul((b.k[i] - a.k[i]) * 32768, blend)) * 2;  // Q31
    }
    void play(const Frame& a) { play(a, a, 0); }

    // One sample at the LPC clock: frequency in Q32 cycles a sample of that
    // clock, with its reciprocal. Excitation and output Q27.
    void render(u32 frequency, const Reciprocal& period, Random& random, i32& excitation, i32& output) {
        i32 this_sample = next_sample_, next_sample = 0;
        const u32 previous = phase_;
        phase_ += frequency;
        if (phase_ < previous) {
            const i32 reset_time = time(phase_, period);
            const i32 reset_sample = reset_time >> 26;  // 32 reset_time
            i32 discontinuity = 0;
            if (pulse_index_ < kPulseSize) {
                pulse_index_ -= reset_sample;
                discontinuity = pulse(pulse_index_);
            }
            this_sample -= mul(discontinuity, this_blep(reset_time));
            next_sample -= mul(discontinuity, next_blep(reset_time));
            pulse_index_ = reset_sample;
        }
        const i32 noise = noise_energy_ >> 4;  // Q31 to Q27
        i32 e = random.sample() > 0 ? noise : -noise;
        if (pulse_index_ < kPulseSize) {
            next_sample += pulse(pulse_index_);
            pulse_index_ += 32;
        }
        e += this_sample;
        e += e >> 1;  // * 1.5
        excitation = e;
        // The lattice: forward errors e[9] to e[0], then the backward ones.
        i32 forward[10];
        for (int i = 9; i >= 0; --i) forward[i] = e -= mul(k_[i], s_[i]);
        forward[0] = clamp(forward[0], -(1 << 28), 1 << 28);  // within +-2
        for (int i = 9; i >= 1; --i) s_[i] = s_[i - 1] + mul(k_[i - 1], forward[i - 1]);
        s_[0] = forward[0];
        output = forward[0];
        next_sample_ = next_sample;
    }

    // phase / frequency in Q31 through the reciprocal: the time since a wrap.
    static i32 time(u32 phase, const Reciprocal& r) {
        const i32 t = over(phase, r);
        return t >= kOne30 ? kOne31 : t * 2;
    }

 private:
    // A sample of the excitation pulse times its energy, Q27.
    i32 pulse(i32 index) const {
        return mul(pulse_energy_, (static_cast<i32>(kSpeechExcitation[index]) - 128) * (1 << 20));
    }

    u32 phase_;
    i32 next_sample_;
    i32 pulse_index_;  // Plaits' excitation_pulse_sample_index_
    i32 noise_energy_, pulse_energy_;  // Q31
    i32 k_[10];  // Q31
    i32 s_[10];  // Q27
};

// Plaits' LPCSpeechSynthController with its word bank, never free-running
// (Weave's trigger is always patched), at Weave's prosody amount and speed of
// 0. HARMONICS picks a bank (-1: the vowels); MORPH scans its frames, or picks
// the word a trigger plays; TIMBRE shifts the formants by changing the LPC
// clock, and stretches the frames toward either end. Plaits decodes the bank
// it plays into RAM; Weave reads frames from flash where Plaits reads them
// from its buffer.
class LpcController {
 public:
    void init() {
        clock_phase_ = 0;
        playback_frame_ = -1;
        last_playback_frame_ = -1;
        remaining_frame_samples_ = 0;
        sample_[0] = sample_[1] = 0;
        next_sample_[0] = next_sample_[1] = 0;
        gain_ = 0;
        synth_.init();
        loaded_bank_ = -1;  // LPCSpeechSynthWordBank::Reset
        rate_ = reciprocal(kClock);
        frequency_ = 0;
        frequency_reciprocal_ = reciprocal(1);
    }

    // Once per block, from TIMBRE (formant_shift).
    void prepare(i32 formant_shift) {
        // rate_ratio = 2^((shift - 0.5) 3). Plaits clocks the LPC at
        // rate_ratio / 6 a sample, 8 kHz at its 48 kHz; Weave keeps 8 kHz at
        // 44.1 kHz (8000 / 44100 a sample), so voices and formants keep their
        // pitch. The comparison's reference clocks upstream the same way.
        const i32 semitones = mul(formant_shift - kOne30, 36 << 16);  // Q16
        const u32 rate = static_cast<u32>(scaled(kClock, transposition(semitones)));
        if (rate != rate_.value) rate_ = reciprocal(rate);
        // Utterances are normalised to 100 Hz: the synth's pitch is
        // f0 / (rate_ratio 100 Hz) times its default 100 / 8000, so
        // f0 (44100 / 8000) / rate_ratio a sample of the LPC clock.
        inverse_ratio_ = transposition(-semitones);
        // The frame length, 1 / 40 s stretched 2^(stretch / 12): 45
        // semitones a unit of TIMBRE below 0.4 and above 0.6.
        i32 stretch = 0;
        if (formant_shift < 858993459) stretch = mul(858993459 - formant_shift, 45 << 16);         // 0.4
        else if (formant_shift > 1288490189) stretch = -mul(formant_shift - 1288490189, 45 << 16); // 0.6
        frame_samples_ = static_cast<u32>(scaled(289013760u, transposition(stretch)) >> 18);  // 1102.5, Q18
    }

    // One chunk at f0 (Q32), Q27. address (MORPH) and formant_shift (TIMBRE) Q31, gain Q31.
    void render(bool trigger, int bank, u32 f0, i32 address, i32 formant_shift, i32 gain, Random& random,
                i32* excitation, i32* output) {
        // f0 5.5125 / rate_ratio, constrained to 0.5 a sample as Plaits constrains it.
        const i64 f = (scaled(f0, inverse_ratio_) * 92484403) >> 24;  // 5.5125, Q24
        const u32 frequency = f >= (1u << 31) ? 1u << 31 : static_cast<u32>(f);
        if (frequency != frequency_) {
            frequency_ = frequency;
            frequency_reciprocal_ = reciprocal(frequency);
        }
        if (bank != -1 && load(bank)) {
            playback_frame_ = -1;
            last_playback_frame_ = -1;
        }
        // Back from a word to the vowels, Plaits replays the rest of the word
        // from past the end of its phoneme table; Weave scans the vowels instead.
        if (bank == -1 && playback_frame_ >= kPhonemes) playback_frame_ = -1;
        const int num_frames = bank == -1 ? kVowels : frames_in(bank);
        if (trigger) {
            if (bank == -1) {
                // A pseudo-random consonant, for one frame: (address + 3 shift + 7 f0) 8.
                const i64 r = (static_cast<i64>(address) * 16 + static_cast<i64>(formant_shift) * 48 +
                               static_cast<i64>(f0) * 56) >> 32;
                playback_frame_ = static_cast<i32>(r) % kConsonants + kVowels;
                last_playback_frame_ = playback_frame_ + 1;
            } else {
                const int words = kSpeechBanks[bank + 1] - kSpeechBanks[bank] - 1;
                int word = static_cast<int>((static_cast<i64>(address) * words) >> 31);
                if (word >= words) word = words - 1;
                const u32 first = kSpeechWords[kSpeechBanks[bank]];
                playback_frame_ = kSpeechWords[kSpeechBanks[bank] + word] - first;
                last_playback_frame_ = kSpeechWords[kSpeechBanks[bank] + word + 1] - first - 1;
            }
            remaining_frame_samples_ = 0;
        }

        if (playback_frame_ == -1 && remaining_frame_samples_ == 0) {
            // Scan: address (num_frames - 1.0001), Q20.
            const i32 span = ((num_frames - 1) << 20) - 105;
            const i32 position = mul(address, span);
            const int integral = position >> 20;
            synth_.play(frame(bank, integral), frame(bank, integral + 1), (position & 0xfffff) << 11);
        } else {
            if (remaining_frame_samples_ == 0) {
                synth_.play(frame(bank, playback_frame_));
                remaining_frame_samples_ = frame_samples_;
                ++playback_frame_;
                if (playback_frame_ >= last_playback_frame_) {
                    playback_frame_ = bank == -1 ? -1 : last_playback_frame_;
                }
            }
            remaining_frame_samples_ -= remaining_frame_samples_ < kChunk ? remaining_frame_samples_ : kChunk;
        }

        // The LPC samples as a staircase at the clock, each step band-limited.
        Ramp gain_ramp(gain_, gain);
        i32 next_0 = next_sample_[0], next_1 = next_sample_[1];
        for (unsigned i = 0; i < kChunk; ++i) {
            i32 this_0 = next_0, this_1 = next_1;
            next_0 = next_1 = 0;
            const u32 previous = clock_phase_;
            clock_phase_ += rate_.value;
            if (clock_phase_ < previous) {
                const i32 t = LpcSynth::time(clock_phase_, rate_);
                i32 new_0, new_1;
                synth_.render(frequency_, frequency_reciprocal_, random, new_0, new_1);
                const i32 d0 = new_0 - sample_[0], d1 = new_1 - sample_[1];
                const i32 this_step = this_blep(t), next_step = next_blep(t);
                this_0 += mul(d0, this_step);
                next_0 += mul(d0, next_step);
                this_1 += mul(d1, this_step);
                next_1 += mul(d1, next_step);
                sample_[0] = new_0;
                sample_[1] = new_1;
            }
            next_0 += sample_[0];
            next_1 += sample_[1];
            const i32 g = gain_ramp.next();
            excitation[i] = mul(this_0, g);
            output[i] = mul(this_1, g);
        }
        gain_ = gain_ramp.value;
        next_sample_[0] = next_0;
        next_sample_[1] = next_1;
    }

 private:
    static const u32 kClock = 779132390u;  // 8000 / 44100, Q32

    // LPCSpeechSynthWordBank::Load: whether the bank changed.
    bool load(int bank) {
        if (bank == loaded_bank_ || bank >= kBanks) return false;
        loaded_bank_ = bank;
        return true;
    }
    static int frames_in(int bank) {
        return kSpeechWords[kSpeechBanks[bank + 1] - 1] - kSpeechWords[kSpeechBanks[bank]];
    }
    static Frame frame(int bank, int index) {
        return bank == -1 ? phoneme(index) : word_frame(kSpeechWords[kSpeechBanks[bank]] + static_cast<u32>(index));
    }

    u32 clock_phase_;
    i32 sample_[2], next_sample_[2];  // excitation, output; Q27
    i32 gain_;
    LpcSynth synth_;
    int playback_frame_, last_playback_frame_;
    u32 remaining_frame_samples_;
    int loaded_bank_;
    u32 frequency_;  // the synth's pitch, Q32 a sample of the LPC clock
    Reciprocal frequency_reciprocal_;
    // Per block.
    Reciprocal rate_;  // the LPC clock, Q32 a sample, and its reciprocal
    Transposition inverse_ratio_;  // 1 / rate_ratio
    u32 frame_samples_;
};
}  // namespace speech
}  // namespace weave
