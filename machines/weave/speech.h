#pragma once
// Plaits' SpeechEngine (plaits/dsp/engine/speech_engine.cc), "vowel and
// speech synthesis", in fixed point, with its three synthesizers:
// speech_naive.h (formant filters), speech_sam.h (SAM's formant sines) and
// speech_lpc.h (LPC words and phonemes).
#include "engines.h"
#include "speech_lpc.h"
#include "speech_naive.h"
#include "speech_sam.h"

namespace weave {
// Plaits' SpeechEngine. HARMONICS crossfades the naive formant synth into
// SAM (0 to 1/6) and SAM into LPC vowels (1/6 to 1/3), then picks LPC vowels
// alone and the five LPC word banks; TIMBRE sets the naive synth's vocal
// register, SAM's formant shift and LPC's, which also speeds its frames up or
// slows them down toward either end; MORPH picks the phoneme or vowel, or
// with a word bank the word each note says (and scans the bank's frames when
// HARMONICS changes bank mid-note). A note starts the LPC vowels with a
// consonant. OUT is the voice, AUX its excitation. Voice::Render sets the
// LPC's prosody amount and speed from the FM and MORPH attenuverters (TRIG
// patched, their CV unpatched): Weave's are at 0, so the LPC follows the
// note without the words' own intonation, at their own pace. The synths
// render Q27 (the naive formants ring up to about 5); OUT and AUX saturate
// at Q29's +-4.
class SpeechEngine {
 public:
    static const bool kPorted = true;

    void init() {
        naive_.init();
        sam_.init();
        lpc_.init();
        random_.init();
        quantized_ = 0;
        mode_ = kNaive;
        blend_ = 0;
        bank_ = -1;
    }

    void prepare(const Controls& c, u32) {
        timbre_ = c.timbre;
        morph_ = c.morph;
        rising_ = (c.trigger & kTriggerRisingEdge) != 0;
        gain_ = kOne31;
        // group = 6 harmonics: up to 1 the naive synth, up to 2 LPC vowels,
        // each crossfaded into SAM by blend = smoothstep(smoothstep(x)).
        if (c.harmonics <= 357913941) {         // 1/6
            mode_ = kNaive;
            blend_ = smooth(smooth(c.harmonics * 6));
            naive_.prepare(c.morph, c.timbre);
        } else if (c.harmonics <= 715827882) {  // 1/3
            mode_ = kVowels;
            blend_ = smooth(smooth(static_cast<i32>(0u - static_cast<u32>(c.harmonics) * 6u)));  // 2 - group
        } else {
            // HysteresisQuantizer2 over 6 steps (0.1 hysteresis) of (group - 2) 0.275:
            // 9.9 harmonics - 3.8, Q24, then the bank, -1 for the vowels.
            mode_ = kWords;
            const i32 value = mul(c.harmonics, 166094438) - 63753421;
            const i32 hysteresis = value > quantized_ * (1 << 24) ? -1677722 : 1677722;
            quantized_ = static_cast<opxy::u8>(clamp((value + hysteresis + (1 << 23)) >> 24, 0, 5));
            bank_ = static_cast<signed char>(quantized_ - 1);
            if (bank_ >= 0) gain_ = c.accent;  // the words carry their own envelope
        }
        if (mode_ != kWords) sam_.prepare(c.morph, c.timbre);
        if (mode_ != kNaive) lpc_.prepare(c.timbre);
    }

    void render(unsigned chunk, u32 f0, i32* out, i32* aux, bool want_out, bool want_aux) {
        // Plaits sees the note's rising edge on its first render.
        const bool trigger = rising_ && chunk == 0;
        if (mode_ == kWords) {
            lpc_.render(trigger, bank_, f0, morph_, timbre_, gain_, random_, aux, out);
        } else {
            if (mode_ == kNaive) naive_.render(f0, aux, out, want_out);
            else lpc_.render(trigger, -1, f0, morph_, timbre_, kOne31, random_, aux, out);
            i32 excitation[kChunk], voice[kChunk];
            sam_.render(f0, excitation, voice, want_out);
            for (unsigned i = 0; i < kChunk; ++i) {
                aux[i] += mul(excitation[i] - aux[i], blend_);
                out[i] += mul(voice[i] - out[i], blend_);
            }
        }
        for (unsigned i = 0; i < kChunk; ++i) {
            out[i] = want_out ? clamp(out[i], -kOne29, kOne29 - 1) * 4 : 0;  // Q27 to Q29
            aux[i] = want_aux ? clamp(aux[i], -kOne29, kOne29 - 1) * 4 : 0;
        }
    }

 private:
    enum Mode { kNaive, kVowels, kWords };

    // x^2 (3 - 2x), Q31.
    static i32 smooth(i32 x) {
        const i32 y = mul(mul(x, x), 3 * kOne29 - (x >> 1));  // Q29
        return y >= kOne29 ? kOne31 : y * 4;
    }

    speech::NaiveSynth naive_;
    speech::SamSynth sam_;
    speech::LpcController lpc_;
    Random random_;
    opxy::u8 quantized_;  // the word bank quantizer's state
    // Per block.
    opxy::u8 mode_;
    signed char bank_;
    bool rising_;
    i32 blend_;  // toward SAM, Q31
    i32 timbre_, morph_, gain_;
};
}  // namespace weave
