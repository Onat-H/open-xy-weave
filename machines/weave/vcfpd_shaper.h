#pragma once
// Plaits' VariableShapeOscillator::Render<sync, true>
// (plaits/dsp/oscillator/variable_shape_oscillator.h) at waveshape 0, in
// fixed point, for the phase distortion engine: its band-limited triangle
// used as a phase modulator instead of a wave.
#include "engines.h"

namespace weave {
namespace vcfpd {
// The phase distortion engine renders 2x oversampled: 32 samples a chunk.
const unsigned kOversampled = 2 * kChunk;

// weave::transposition for Q24 semitones (within +-127), through a Q28
// octave fraction: exact to about 5e-9 instead of the 4e-7 that Q16
// semitones allow, which the steepest phase modulations magnify, and
// exact at whole octaves. Once a block; the division by 3 is a multiply.
inline Transposition transposition24(i32 semitones) {
    const i32 third = semitones / 3;
    const i32 octaves = third * 4 + (semitones - third * 3) * 4 / 3;  // / 12, Q28
    const u32 fraction = static_cast<u32>(octaves) & 0xfffffffu;
    const u32 fine = (fraction >> 12) & 0xffu, weight = fraction & 0xfffu;
    const i32 low = kExp2Fine[fine], high = kExp2Fine[fine + 1];
    const i32 fine_ratio = low + static_cast<i32>((static_cast<u32>(high - low) * weight) >> 12);
    Transposition t;
    t.mantissa = mul(kExp2[fraction >> 20], fine_ratio) * 2;  // Q30 product, below 2^31
    t.shift = (octaves >> 28) + 1;
    return t;
}

// f * ratio, saturating at Plaits' maximum frequency, as weave::transpose
// but exact for whole octaves: at HARMONICS' integer ratios (x4, x8) the
// triangle's wraps coincide with the master's, as in Plaits' float
// product, instead of drifting past them by an LSB (transpose halves f
// first). One 64-bit product a chunk.
inline u32 transpose_exact(u32 f, const Transposition& t) {
    const i64 product = static_cast<i64>(wide(f, static_cast<u32>(t.mantissa)));  // f ratio 2^(31 - shift)
    const i32 down = 31 - t.shift;                          // 20..41 within +-127 semitones
    if (down <= 0) return kMaxFrequency;
    if (down >= 63) return 0;
    const i64 scaled = product >> down;
    return scaled >= static_cast<i64>(kMaxFrequency) ? kMaxFrequency : static_cast<u32>(scaled);
}

// stmlib::ParameterInterpolator over an oversampled chunk (PhaseShaper
// lands its states on the targets).
struct Ramp2x {
    i32 value, step;
    Ramp2x(i32 state, i32 target) : value(state), step((target - state) / static_cast<i32>(kOversampled)) {}
    i32 next() { return value += step; }
};

// A master phasor, and a triangle peaking at pw (Plaits' variable shape at
// waveshape 0: no square, no saw) at its own frequency, synced to the master
// (kSync) or free-running. The output is a phase, Q32 cycles: the master's,
// plus amount times the triangle (0..1). Synced, the triangle fades in and
// out over each master cycle, 4 p (1 - p) (2 - 4 p (1 - p)), and the master
// phasor bends toward p^4 with pw's asymmetry, so its wrap stays smooth.
// The pulse width holds for the chunk (the engine steps it), as in
// VariableShapeOscillator.
template <bool kSync>
class PhaseShaper {
 public:
    void init() {
        master_phase_ = 0;
        slave_phase_ = 0;
        next_sample_ = 0;
        previous_pw_ = kHalfCycle;
        high_ = false;
        master_frequency_ = 0;
        slave_frequency_ = 42949673;  // 0.01
        phase_modulation_ = 0;
        pw_.set(kHalfCycle);
        master_edge_.init();
        slave_edge_.init();
    }

    // amount Q28 (0..8): Plaits' phase modulation amount.
    void render(u32 master_frequency, u32 frequency, u32 pw, i32 amount, u32* out) {
        if (master_frequency > kMaxFrequency) master_frequency = kMaxFrequency;
        if (frequency > kMaxFrequency) frequency = kMaxFrequency;
        pw = frequency >= kMaxFrequency ? kHalfCycle : constrain_pulse_width(pw, frequency);
        if (pw != pw_.value) pw_.set(pw);
        // |pw - 0.5| * 2, Q31.
        const i32 asymmetry = static_cast<i32>(pw >= kHalfCycle ? pw - kHalfCycle : kHalfCycle - pw);
        if (kSync) master_edge_.prepare(master_frequency_, master_frequency);
        slave_edge_.prepare(slave_frequency_, frequency);
        Ramp2x master_fm(static_cast<i32>(master_frequency_), static_cast<i32>(master_frequency));
        Ramp2x fm(static_cast<i32>(slave_frequency_), static_cast<i32>(frequency));
        Ramp2x modulation(phase_modulation_, amount);
        i32 next_sample = next_sample_;
        u32 master_phase = master_phase_, slave_phase = slave_phase_;
        for (unsigned i = 0; i < kOversampled; ++i) {
            i32 this_sample = next_sample;
            next_sample = 0;
            const u32 master = static_cast<u32>(master_fm.next());
            const u32 slave = static_cast<u32>(fm.next());

            bool reset = false, transition_during_reset = false;
            i32 reset_time = 0;
            const u32 previous_master = master_phase;
            master_phase += master;
            if (kSync && master_phase < previous_master) {
                reset_time = master_edge_.at(master_phase, master);
                // Where the triangle was at the reset. At an integer ratio
                // its wrap (or, at ratio 0.5 and pw 0.5, its peak) falls on
                // the reset exactly, where Plaits' >= counts it as passed;
                // the truncated products here would leave it a few LSBs
                // short, so the phase rounds up by 16 (4e-9 cycles).
                const u32 at_reset = slave_phase + static_cast<u32>(mul(static_cast<i32>(slave), kOne31 - reset_time)) + 16u;
                reset = true;
                if (at_reset < slave_phase) transition_during_reset = true;
                if (!high_ && at_reset >= pw_.value) transition_during_reset = true;
                const i32 value = triangle(at_reset);
                this_sample -= mul(value, this_blep(reset_time));
                next_sample -= mul(value, next_blep(reset_time));
            }

            const u32 previous_slave = slave_phase;
            slave_phase += slave;
            bool wrapped = slave_phase < previous_slave;
            while (transition_during_reset || !reset) {
                if (!high_) {
                    if (!wrapped && slave_phase < pw_.value) break;
                    const i32 t = previous_pw_ == pw_.value ? slave_edge_.at(slave_phase - pw_.value, slave)
                        : ratio(slave_phase - pw_.value, previous_pw_ - pw_.value + slave);
                    const i32 step = pw_.slope_step(slave);
                    this_sample -= mul(step, this_integrated_blep(t));
                    next_sample -= mul(step, next_integrated_blep(t));
                    high_ = true;
                }
                if (high_) {
                    if (!wrapped) break;
                    wrapped = false;
                    const i32 t = slave_edge_.at(slave_phase, slave);
                    const i32 step = pw_.slope_step(slave);
                    this_sample += mul(step, this_integrated_blep(t));
                    next_sample += mul(step, next_integrated_blep(t));
                    high_ = false;
                }
            }
            if (reset) {
                slave_phase = static_cast<u32>(mul(static_cast<i32>(slave), reset_time));
                high_ = false;
            }
            next_sample += triangle(slave_phase);
            previous_pw_ = pw_.value;

            u32 phasor = master_phase;
            if (kSync) {
                // w = 4 p (1 - p); the triangle times w (2 - w) = 1 - (1 - w)^2.
                const i32 w = mul(static_cast<i32>(master_phase >> 1), static_cast<i32>((0u - master_phase) >> 1)) * 2;  // Q30
                const i32 u = kOne30 - w;
                this_sample = mul(this_sample, kOne30 - mul(u, u) * 2) * 2;
                // phasor + (p^4 - p) |pw - 0.5| * 2.
                if (asymmetry) {
                    const i32 p = static_cast<i32>(phasor >> 1), p2 = mul(p, p);
                    phasor += static_cast<u32>(mul(mul(p2, p2) - p, asymmetry) * 2);
                }
            }
            out[i] = phasor + (static_cast<u32>(mul(modulation.next(), this_sample)) << 5);  // Q28 x Q30, Q27 to Q32
        }
        master_phase_ = master_phase;
        slave_phase_ = slave_phase;
        // The ramps' states land on their targets, as Plaits' float ones do
        // (a truncated step would leave them up to 31 steps short for good).
        master_frequency_ = master_frequency;
        slave_frequency_ = frequency;
        phase_modulation_ = amount;
        next_sample_ = next_sample;
    }

 private:
    // The naive triangle, 0 at the wrap, 1 at pw; Q30.
    i32 triangle(u32 phase) const { return phase < pw_.value ? pw_.rising(phase) : pw_.falling(phase); }

    u32 master_phase_;
    u32 slave_phase_;
    i32 next_sample_;  // Q30
    u32 previous_pw_;
    bool high_;
    u32 master_frequency_;
    u32 slave_frequency_;
    i32 phase_modulation_;  // Q28
    PulseWidth pw_;
    EdgeTimer master_edge_, slave_edge_;
};
}  // namespace vcfpd
}  // namespace weave
