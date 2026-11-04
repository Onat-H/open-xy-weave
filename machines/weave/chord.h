#pragma once
// Plaits' ChordEngine (plaits/dsp/engine/chord_engine.cc), "chords", in fixed
// point, with its ChordBank (chords_bank.h) and its two oscillators
// (chords_oscillators.h).
#include "chords_oscillators.h"

namespace weave {
// Plaits' ChordEngine, "chords": four-note chords, each note a divide-down
// organ voice or a wavetable voice. HARMONICS selects among 11 chords
// (octave, fifth, sus4, minor, m7, m9, m11, 69, M9, M7, major). TIMBRE
// inverts the chord: from two octaves below the note, one note at a time
// crossfades an octave up into the next of five voices, 20 steps up to about
// three octaves above. MORPH sweeps the organ's registration from a bright
// mixture of 8', 4' and 2' saws and squares (0) to a plain square (0.47),
// then crossfades voice by voice (to 0.57) to the wavetable voices, which
// scan through 15 waves from 0.535. AUX: the root's voices, times 3; OUT
// holds every note.
class ChordEngine {
 public:
    static const bool kPorted = true;

    // settle: start the smoothed controls at their first values, as a
    // running Plaits holds them, rather than gliding up from 0 at every note
    // (the comparison with upstream, which starts its engines fresh, does not).
    void init(bool settle) {
        settle_ = settle;
        for (unsigned v = 0; v < chords::kVoices; ++v) {
            divide_down_[v].init();
            wavetable_[v].init();
        }
        bank_.init();
        morph_lp_ = 0;
        timbre_lp_ = 0;
        morph_ = timbre_ = 0;
        registered_ = inverted_ = -1;  // no control is negative
        revision_ = 0;
    }

    // The quantizer settles on its first call, so the four renders of a
    // block, which Plaits would each give it, need only one.
    void prepare(const Controls& c, u32) {
        bank_.set_chord(c.harmonics);
        morph_ = c.morph;
        timbre_ = c.timbre;
        if (settle_) {
            morph_lp_ = morph_;
            timbre_lp_ = timbre_;
            settle_ = false;
        }
    }

    // AUX is the root's voices alone; without OUT the others are skipped.
    void render(unsigned, u32 f0, i32* out, i32* aux, bool want_out, bool want_aux) {
        morph_lp_ += mul(morph_ - morph_lp_, chords::kOnePole);
        timbre_lp_ += mul(timbre_ - timbre_lp_, chords::kOnePole);

        // The registration: 1 - 2.15 morph, floored at 0, across 7 of 8 rows;
        // like the inversion, recomputed only when its smoothed control moves.
        if (morph_lp_ != registered_) {
            const i32 brightness = mul(morph_lp_, 1154272512);  // 2.15 morph / 4, Q31
            const i32 position = brightness >= (1 << 29) ? 0 : mul(kOne31 - brightness * 4, 939389888);  // * 6.999 / 16, Q27
            chords::registration(kChordRegistrations, position, registration_);
            registered_ = morph_lp_;
            ++revision_;
        }
        if (timbre_lp_ != inverted_) {
            mask_ = bank_.invert(timbre_lp_, note_, octave_, amplitude_);
            inverted_ = timbre_lp_;
        }
        const unsigned* note = note_;
        const unsigned* octave = octave_;
        const i32* amplitude = amplitude_;
        const unsigned mask = mask_;
        const u32* ratios = bank_.ratios();

        for (unsigned i = 0; i < kChunk; ++i) out[i] = aux[i] = 0;
        const i32 waveform = morph_lp_ > kWaveformFrom ? mul(morph_lp_ - kWaveformFrom, 1154272512) * 4 : 0;  // 2.15 (morph - 0.535)
        for (unsigned v = 0; v < chords::kVoices; ++v) {
            const bool root = (mask >> v) & 1;
            if (!want_out && !root) continue;
            // 50 (morph - fade point) within 0..1: this voice's wavetable share.
            const i32 above = morph_lp_ - kChordFadePoints[v];
            const i32 wavetable = above <= 0 ? 0 : above >= 42949673 ? kOne31 : above * 50;
            i32* destination = root ? aux : out;
            const u32 f = chords::note_frequency(f0, ratios[note[v]], octave[v]);
            const i32 divide_down = mul(kOne31 - wavetable, chords::divide_down_gain(f));
            if (wavetable) wavetable_[v].render(detune(f), mul(amplitude[v], wavetable), waveform, destination);
            if (divide_down) divide_down_[v].render(f, registration_, revision_, mul(amplitude[v], divide_down), destination);
        }
        // Saturating at Q29's +-4, beyond the clip that follows the gain.
        if (want_out) {
            for (unsigned i = 0; i < kChunk; ++i) out[i] = add_saturating(out[i], aux[i]);
        } else {
            for (unsigned i = 0; i < kChunk; ++i) out[i] = 0;
        }
        if (want_aux) {
            for (unsigned i = 0; i < kChunk; ++i) aux[i] = add_saturating(add_saturating(aux[i], aux[i]), aux[i]);
        } else {
            for (unsigned i = 0; i < kChunk; ++i) aux[i] = 0;
        }
    }

 private:
    static const i32 kWaveformFrom = 1148903808;  // 0.535
    static const u32 kDetune = 2156073472u;       // the wavetable voices' 1.004, Q31

    // f * 1.004, Q32; the oscillator holds it at Plaits' maximum frequency.
    static u32 detune(u32 f) {
        return f >= kMaxFrequency ? kMaxFrequency : static_cast<u32>(wide(f, kDetune) >> 31);
    }

    chords::StringSynthOscillator divide_down_[chords::kVoices];
    chords::WavetableOscillator wavetable_[chords::kVoices];
    chords::ChordBank bank_;
    i32 morph_lp_, timbre_lp_;  // Plaits' ONE_POLE per render, Q31
    bool settle_;
    i32 morph_, timbre_;        // per block
    // The registration and inversion, and the smoothed controls they hold for.
    i32 registration_[chords::kFootages];
    unsigned note_[chords::kVoices], octave_[chords::kVoices], mask_;
    i32 amplitude_[chords::kVoices];
    i32 registered_, inverted_;
    u32 revision_;  // counts the registration's changes, for the oscillators
};
}  // namespace weave
