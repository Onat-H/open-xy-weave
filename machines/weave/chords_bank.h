#pragma once
// Plaits' ChordBank (plaits/dsp/chords/chord_bank.cc) with stmlib's
// HysteresisQuantizer2 (stmlib/dsp/hysteresis_quantizer.h), and the
// registration and gain helpers the chord and string machine engines share,
// in fixed point.
#include "engines.h"

namespace weave {
namespace chords {
const unsigned kNotes = 4;   // a chord's notes, Plaits' kChordNumNotes
const unsigned kVoices = 5;  // with the note an inversion doubles, kChordNumVoices
const unsigned kFootages = 6;  // saw and square 8', 4' and 2'; a 7th, saw 1', is always 0

const i32 kOnePole = 214748368;  // ONE_POLE coefficient 0.1f, Q31

// A chord note's frequency: f0 times its kChordRatios entry (0.998 times the
// interval, Q30) times 2^octave / 4, Q32. Plaits multiplies in float; the
// product is taken in 64 bits, so the note stays exact to a Q32 step at any
// octave. f0 is held below 0.5 (Plaits' engines silence everything above),
// and the result saturates at 1.0.
inline u32 note_frequency(u32 f0, u32 ratio, unsigned octave) {
    const u64 product = wide(f0 > 0x7fffffffu ? 0x7fffffffu : f0, ratio);  // Q62
    const u64 f = product >> (32 - octave);
    return f > 0xffffffff ? 0xffffffffu : static_cast<u32>(f);
}

// Plaits' divide-down gain, 4 - 32 f within 0..1, Q31: notes above 0.125
// cycles a sample fall silent.
inline i32 divide_down_gain(u32 f) {
    if (f >= (1u << 29)) return 0;
    if (f <= (3u << 27)) return kOne31;
    return static_cast<i32>(((1u << 29) - f) << 4);
}

// Plaits' ComputeRegistration: the footage amplitudes at a position (Q27,
// the row and a fraction) between two rows of a registration table, Q29.
inline void registration(const i32* table, i32 position, i32* amplitudes) {
    const i32* a = table + (position >> 27) * kFootages;
    const i32 fraction = (position & ((1 << 27) - 1)) << 4;  // Q31
    for (unsigned k = 0; k < kFootages; ++k) amplitudes[k] = a[k] + mul(a[k + kFootages] - a[k], fraction);
}

// Plaits' ChordBank: the chord HARMONICS selects among 11, through a
// quantizer with hysteresis, and its inversions.
class ChordBank {
 public:
    void init() { chord_ = 0; }

    // HysteresisQuantizer2(11 steps, 0.075, asymmetric) of 1.02 harmonics:
    // value = 11.22 harmonics - 0.5, rounded 0.075 toward the last chord.
    void set_chord(i32 harmonics) {
        const i32 value = mul(harmonics, 1505922816) - (1 << 26);  // Q27
        const i32 hysteresis = value > static_cast<i32>(chord_ << 27) ? -kHysteresis : kHysteresis;
        const i32 q = (value + hysteresis + (1 << 26)) >> 27;
        chord_ = static_cast<u32>(clamp(q, 0, kChords - 1));
    }

    // The chord's note ratios, Q30, root first.
    const u32* ratios() const { return kChordRatios + chord_ * kNotes; }

    // Plaits' ComputeChordInversion: inversion (Q31, 0..1) rotates the
    // chord's notes through the 5 voices, 20 steps, each moving one note an
    // octave up by crossfading it from one voice into the next. For each
    // voice, the chord note it plays, its octave (transposition 2^octave / 4)
    // and amplitude (Q31); returns the voices holding the root, which Plaits
    // sends to AUX.
    unsigned invert(i32 inversion, unsigned* note, unsigned* octave, i32* amplitude) const {
        const i64 scaled = wide(inversion, static_cast<i32>(kNotes * kVoices));  // Q31
        const u32 integral = static_cast<u32>(scaled >> 31);                 // 0..19
        const i32 fractional = static_cast<i32>(scaled & 0x7fffffff);
        const u32 rotations = integral / kNotes, rotated = integral % kNotes;
        unsigned mask = 0;
        for (unsigned i = 0; i < kNotes; ++i) {
            const unsigned exponent = (kNotes - 1 + integral - i) / kNotes;
            // (i + kVoices - rotations) % kVoices and the voice before it,
            // without a division: the sum lies within 1..2 kVoices - 2.
            unsigned target = i + kVoices - rotations;
            if (target >= kVoices) target -= kVoices;
            const unsigned previous = target ? target - 1 : kVoices - 1;
            if (i == rotated) {
                note[target] = note[previous] = i;
                octave[target] = exponent;
                octave[previous] = exponent + 1;
                amplitude[previous] = fractional >> 2;            // 0.25 fractional
                amplitude[target] = (kOne31 - fractional) >> 2;   // 0.25 (1 - fractional)
            } else {
                const unsigned voice = i < rotated ? previous : target;
                note[voice] = i;
                octave[voice] = exponent;
                amplitude[voice] = kBaseGain;
            }
            if (i == 0) {
                if (i >= rotated) mask |= 1u << target;
                mask |= 1u << previous;  // i <= rotated
            }
        }
        return mask;
    }

 private:
    static const i32 kChords = 11;
    static const i32 kHysteresis = 10066330;  // 0.075, Q27
    static const i32 kBaseGain = 536870912;   // 0.25
    u32 chord_;
};
}  // namespace chords
}  // namespace weave
