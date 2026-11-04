#pragma once
// Plaits' StringMachineEngine (plaits/dsp/engine2/string_machine_engine.cc),
// "string machine", in fixed point, with its ChordBank (chords_bank.h), its
// divide-down voices (chords_oscillators.h), and its filters and ensemble
// (chords_ensemble.h).
#include "chords_oscillators.h"
#include "chords_ensemble.h"

namespace weave {
// Plaits' StringMachineEngine, "string machine": a four-note chord of
// divide-down organ voices, its notes alternating between two channels,
// each through a low-pass filter, cross-mixed and into an ensemble chorus.
// HARMONICS selects among the 11 chords (octave to major). TIMBRE opens the
// filters (2.2 times the note, up to 120 semitones higher; the second
// channel's half as high again) and sets the ensemble: dry at 0.5, wetter
// toward either end, its sweep deeper as TIMBRE rises. MORPH sets the
// registration, from saw 8' through mixtures of saws and squares to square
// 8'. OUT: the first channel (the chord's first and third notes) with the
// second at half its level; AUX: the second (second and fourth notes) with
// the first at half its level.
class StringMachineEngine {
 public:
    static const bool kPorted = true;

    // settle: start the smoothed controls at their first values, as a
    // running Plaits holds them, rather than gliding up from 0 at every note
    // (the comparison with upstream, which starts its engines fresh, does not).
    void init(bool settle) {
        settle_ = settle;
        for (unsigned n = 0; n < chords::kNotes; ++n) divide_down_[n].init();
        bank_.init();
        morph_lp_ = 0;
        morph_ = 0;
        svf_[0].init();
        svf_[1].init();
        ensemble_.init();
        opening_ = transposition(0);
        amount_ = 0;
        depth_ = 0;
        shift_ = 0;
        registered_ = -1;  // MORPH is never negative
        revision_ = 0;
    }

    // Plaits reads TIMBRE unfiltered (its smoothed copy goes unused), and
    // the chord quantizer settles on its first call: both once a block.
    void prepare(const Controls& c, u32) {
        bank_.set_chord(c.harmonics);
        morph_ = c.morph;
        if (settle_) {
            morph_lp_ = morph_;
            settle_ = false;
        }
        opening_ = transposition(mul(c.timbre, 120 << 16));  // 120 timbre semitones
        const i32 offset = absolute(c.timbre - kOne30);
        amount_ = offset >= kOne30 ? kOne31 : offset * 2;     // |timbre - 0.5| * 2
        depth_ = 751619264 + mul(c.timbre, 1395864320);        // 0.35 + 0.65 timbre
        shift_ = c.rate_shift;
    }

    // Both outputs mix both channels; an unheard one only skips its chorus.
    void render(unsigned, u32 f0, i32* out, i32* aux, bool want_out, bool want_aux) {
        morph_lp_ += mul(morph_ - morph_lp_, chords::kOnePole);
        if (morph_lp_ != registered_) {
            chords::registration(kStringMachineRegistrations, mul(morph_lp_, 1342043008), registration_);  // * 9.999 / 16, Q27
            registered_ = morph_lp_;
            ++revision_;
        }

        for (unsigned i = 0; i < kChunk; ++i) out[i] = aux[i] = 0;
        const u32* ratios = bank_.ratios();
        for (unsigned n = 0; n < chords::kNotes; ++n) {
            const u32 f = chords::note_frequency(f0, ratios[n], 2);
            divide_down_[n].render(f, registration_, revision_, chords::divide_down_gain(f) >> 2, n & 1 ? aux : out);  // 0.25 gain
        }

        // The filters: 2.2 f0 (Plaits' f0, 0.998 times the note) up by the
        // opening, the second 1.5 times higher; both held at 0.158. At half the
        // rate they step twice a sample at the full rate's coefficients, past
        // the 0.158 a naive filter holds at its own rate.
        const u32 real = f0 >> shift_, root = real > 0x7fffffffu ? 0x7fffffffu : real;
        const u64 base = wide(root, kCutoffRatio) >> 30;
        const u32 cutoff = transpose(base > kMaxFrequency ? kMaxFrequency : static_cast<u32>(base), opening_, chords::kSvfLimit);
        svf_[0].set(cutoff);
        svf_[1].set(cutoff >= chords::kSvfLimit - (cutoff >> 1) ? chords::kSvfLimit : cutoff + (cutoff >> 1));
        if (shift_) {
            for (unsigned i = 0; i < kChunk; ++i) {
                svf_[0].process(out[i]);
                svf_[1].process(aux[i]);
                const i32 l = svf_[0].process(out[i]), r = svf_[1].process(aux[i]);
                out[i] = mul(l, kMain) + mul(r, kBleed);
                aux[i] = mul(r, kMain) + mul(l, kBleed);
            }
        } else {
            for (unsigned i = 0; i < kChunk; ++i) {
                const i32 l = svf_[0].process(out[i]), r = svf_[1].process(aux[i]);
                out[i] = mul(l, kMain) + mul(r, kBleed);
                aux[i] = mul(r, kMain) + mul(l, kBleed);
            }
        }
        ensemble_.process(amount_, depth_, shift_, out, aux, want_out, want_aux);
        if (!want_out)
            for (unsigned i = 0; i < kChunk; ++i) out[i] = 0;
        if (!want_aux)
            for (unsigned i = 0; i < kChunk; ++i) aux[i] = 0;
    }

 private:
    static const u32 kCutoffRatio = 2357507661u;  // 2.2f * 0.998f, Q30
    static const i32 kMain = 1417339264;          // 0.66f
    static const i32 kBleed = 708669632;          // 0.33f

    chords::ChordBank bank_;
    chords::Ensemble ensemble_;
    chords::StringSynthOscillator divide_down_[chords::kNotes];
    chords::Svf svf_[2];
    i32 morph_lp_;  // Plaits' ONE_POLE per render, Q31
    bool settle_;
    // The registration, the smoothed MORPH it holds for, and its changes.
    i32 registration_[chords::kFootages];
    i32 registered_;
    u32 revision_;
    // Per block.
    i32 morph_;
    Transposition opening_;
    i32 amount_, depth_;
    u32 shift_;  // Controls' rate_shift
};
}  // namespace weave
