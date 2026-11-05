#pragma once
// Plaits' band-limited oscillators (plaits/dsp/oscillator), in fixed point.
// Each renders one 16-sample chunk to a Q29 buffer of (2x - 1), as Plaits
// writes its float output. Frequencies interpolate per sample over the chunk
// as stmlib's ParameterInterpolator does; the pulse width holds for the chunk
// (the engine steps it toward its target over a block), so its reciprocals,
// Plaits' per-sample 1 / pw and 1 / (1 - pw), are computed only when it moves.
#include "fixed.h"

namespace weave {
// A pulse width and the reciprocals of both of its segments.
struct PulseWidth {
    u32 value;
    Reciprocal up, down;  // 1 / pw, 1 / (1 - pw)

    void set(u32 pw) {
        value = pw;
        up = reciprocal(pw);
        down = reciprocal(0u - pw);
    }
    // The triangle's value on the rising and falling segment, Q30.
    i32 rising(u32 phase) const { return over(phase, up); }
    i32 falling(u32 phase) const { return over(0u - phase, down); }
    // (1 / pw + 1 / (1 - pw)) * frequency: the slope change at an edge, Q30.
    i32 slope_step(u32 frequency) const {
        return minimum(over(frequency, up), kOne30 - 1) + minimum(over(frequency, down), kOne30 - 1);
    }
};

// Plaits keeps the pulse width at least two samples from either edge.
inline u32 constrain_pulse_width(u32 pw, u32 frequency) {
    if (frequency == 0) return pw ? pw : 1;
    return clampu(pw, frequency * 2, 0u - frequency * 2);
}

// Plaits' Oscillator with OSCILLATOR_SHAPE_SLOPE: a triangle whose peak
// sits at pw, without external FM.
class SlopeOscillator {
 public:
    void init() {
        phase_ = kHalfCycle;
        next_sample_ = 0;
        high_ = true;
        frequency_ = 4294967;  // 0.001
        pw_.set(kHalfCycle);
        edge_.init();
    }

    void render(u32 frequency, u32 pw, i32* out) {
        frequency = clampu(frequency, kMinFrequency, kMaxFrequency);
        pw = constrain_pulse_width(pw, frequency);
        if (pw != pw_.value) pw_.set(pw);
        edge_.prepare(frequency_, frequency);
        Ramp fm(static_cast<i32>(frequency_), static_cast<i32>(frequency));
        i32 next_sample = next_sample_;
        for (unsigned i = 0; i < kChunk; ++i) {
            i32 this_sample = next_sample;
            next_sample = 0;
            const u32 f = static_cast<u32>(fm.next());
            const u32 previous = phase_;
            phase_ += f;
            const bool wrapped = phase_ < previous;
            const bool below = !wrapped && phase_ < pw_.value;
            if (high_ != below) {
                const i32 t = edge_.at(phase_ - pw_.value, f);
                const i32 step = pw_.slope_step(f);
                this_sample -= mul(step, this_integrated_blep(t));
                next_sample -= mul(step, next_integrated_blep(t));
                high_ = below;
            }
            if (wrapped) {
                const i32 t = edge_.at(phase_, f);
                const i32 step = pw_.slope_step(f);
                this_sample += mul(step, this_integrated_blep(t));
                next_sample += mul(step, next_integrated_blep(t));
                high_ = true;
            }
            next_sample += high_ ? pw_.rising(phase_) : pw_.falling(phase_);
            out[i] = this_sample - kOne29;
        }
        frequency_ = static_cast<u32>(fm.value);
        next_sample_ = next_sample;
    }

 private:
    u32 phase_;
    i32 next_sample_;
    bool high_;
    u32 frequency_;
    PulseWidth pw_;
    EdgeTimer edge_;
};

// Plaits' VariableShapeOscillator with hard sync: triangle at waveshape 0,
// saw at 0.5, square at 1, the pulse width skewing both; a master phase
// resets the slave.
class VariableShapeOscillator {
 public:
    void init() {
        master_phase_ = 0;
        slave_phase_ = 0;
        next_sample_ = 0;
        previous_pw_ = kHalfCycle;
        high_ = false;
        master_frequency_ = 0;
        slave_frequency_ = 42949673;  // 0.01
        waveshape_ = 0;
        pw_.set(kHalfCycle);
        master_edge_.init();
        slave_edge_.init();
    }

    void set_master_phase(u32 phase) { master_phase_ = phase; }

    void render(u32 master_frequency, u32 frequency, u32 pw, i32 waveshape, i32* out) {
        if (master_frequency > kMaxFrequency) master_frequency = kMaxFrequency;
        if (frequency > kMaxFrequency) frequency = kMaxFrequency;
        pw = frequency >= kMaxFrequency ? kHalfCycle : constrain_pulse_width(pw, frequency);
        if (pw != pw_.value) pw_.set(pw);
        master_edge_.prepare(master_frequency_, master_frequency);
        slave_edge_.prepare(slave_frequency_, frequency);
        const Ramp master_fm(static_cast<i32>(master_frequency_), static_cast<i32>(master_frequency));
        const Ramp fm(static_cast<i32>(slave_frequency_), static_cast<i32>(frequency));
        const Ramp shape(waveshape_, waveshape);
        // While all three rest, as past a note's first chunk, a loop with them held.
        if (master_fm.step == 0 && fm.step == 0 && shape.step == 0) {
            run(Held(master_fm.value), Held(fm.value), Held(shape.value), out);
        } else {
            run(master_fm, fm, shape, out);
        }
    }

    // A chunk nobody hears, with no master (no resets): the slave's phase
    // lands where render's would, at the ramps' ends, its next sample the
    // naive wave's. Only an edge on the chunk's last sample would have left
    // more there, which matters only to an oscillator faded in from silence.
    void skip(u32 frequency, i32 waveshape) {
        if (frequency > kMaxFrequency) frequency = kMaxFrequency;
        const Ramp fm(static_cast<i32>(slave_frequency_), static_cast<i32>(frequency));
        const Ramp shape(waveshape_, waveshape);
        slave_phase_ += (slave_frequency_ << kChunkShift) + static_cast<u32>(fm.step) * kChunkSteps;
        slave_frequency_ += static_cast<u32>(fm.step) << kChunkShift;
        waveshape_ += shape.step * static_cast<i32>(kChunk);
        const i32 ws = waveshape_;
        high_ = slave_phase_ >= pw_.value;
        next_sample_ = naive(slave_phase_, ws > kOne30 ? (ws - kOne30) * 2 : 0, ws < kOne30 ? kOne31 - ws * 2 : 0);
    }

 private:
    static const u32 kChunkSteps = kChunk * (kChunk + 1) / 2;  // 1 + 2 + ... of the ramp's steps

    template <class R>
    void run(R master_fm, R fm, R shape, i32* out) {
        i32 next_sample = next_sample_;
        for (unsigned i = 0; i < kChunk; ++i) {
            i32 this_sample = next_sample;
            next_sample = 0;
            const u32 master = static_cast<u32>(master_fm.next());
            const u32 slave = static_cast<u32>(fm.next());
            const i32 ws = shape.next();
            const i32 square_amount = ws > kOne30 ? (ws - kOne30) * 2 : 0;
            const i32 triangle_amount = ws < kOne30 ? kOne31 - ws * 2 : 0;

            bool reset = false, transition_during_reset = false;
            i32 reset_time = 0;
            const u32 previous_master = master_phase_;
            master_phase_ += master;
            if (master_phase_ < previous_master) {
                reset_time = master_edge_.at(master_phase_, master);
                const u32 at_reset = slave_phase_ + static_cast<u32>(mul(static_cast<i32>(slave), kOne31 - reset_time));
                reset = true;
                if (at_reset < slave_phase_) transition_during_reset = true;
                if (!high_ && at_reset >= pw_.value) transition_during_reset = true;
                const i32 value = naive(at_reset, square_amount, triangle_amount);
                this_sample -= mul(value, this_blep(reset_time));
                next_sample -= mul(value, next_blep(reset_time));
            }

            const u32 previous_slave = slave_phase_;
            slave_phase_ += slave;
            bool wrapped = slave_phase_ < previous_slave;
            while (transition_during_reset || !reset) {
                if (!high_) {
                    if (!wrapped && slave_phase_ < pw_.value) break;
                    const i32 t = previous_pw_ == pw_.value ? slave_edge_.at(slave_phase_ - pw_.value, slave)
                        : ratio(slave_phase_ - pw_.value, previous_pw_ - pw_.value + slave);
                    const i32 step = triangle_amount ? mul(pw_.slope_step(slave), triangle_amount) : 0;
                    this_sample += mul(square_amount, this_blep(t)) >> 1;
                    next_sample += mul(square_amount, next_blep(t)) >> 1;
                    this_sample -= mul(step, this_integrated_blep(t));
                    next_sample -= mul(step, next_integrated_blep(t));
                    high_ = true;
                }
                if (high_) {
                    if (!wrapped) break;
                    wrapped = false;
                    const i32 t = slave_edge_.at(slave_phase_, slave);
                    const i32 step = triangle_amount ? mul(pw_.slope_step(slave), triangle_amount) : 0;
                    this_sample -= mul(kOne31 - triangle_amount, this_blep(t)) >> 1;
                    next_sample -= mul(kOne31 - triangle_amount, next_blep(t)) >> 1;
                    this_sample += mul(step, this_integrated_blep(t));
                    next_sample += mul(step, next_integrated_blep(t));
                    high_ = false;
                }
            }
            if (reset) {
                slave_phase_ = static_cast<u32>(mul(static_cast<i32>(slave), reset_time));
                high_ = false;
            }
            next_sample += naive(slave_phase_, square_amount, triangle_amount);
            previous_pw_ = pw_.value;
            out[i] = this_sample - kOne29;
        }
        master_frequency_ = static_cast<u32>(master_fm.value);
        slave_frequency_ = static_cast<u32>(fm.value);
        waveshape_ = shape.value;
        next_sample_ = next_sample;
    }

    // Saw, crossfaded to square, then to triangle, Q30.
    i32 naive(u32 phase, i32 square_amount, i32 triangle_amount) const {
        const bool rising = phase < pw_.value;
        i32 saw = static_cast<i32>(phase >> 2);
        saw += mul((rising ? 0 : kOne30) - saw, square_amount);
        if (triangle_amount) saw += mul((rising ? pw_.rising(phase) : pw_.falling(phase)) - saw, triangle_amount);
        return saw;
    }

    u32 master_phase_;
    u32 slave_phase_;
    i32 next_sample_;
    u32 previous_pw_;
    bool high_;
    u32 master_frequency_;
    u32 slave_frequency_;
    i32 waveshape_;
    PulseWidth pw_;
    EdgeTimer master_edge_, slave_edge_;
};

// Plaits' VariableSawOscillator: a saw with a notch at pw (waveshape 0)
// morphing into a triangle peaking at pw (waveshape 1).
class VariableSawOscillator {
 public:
    void init() {
        phase_ = 0;
        next_sample_ = 0;
        previous_pw_ = kHalfCycle;
        high_ = false;
        wrap_pending_ = false;
        frequency_ = 42949673;  // 0.01
        waveshape_ = 0;
        pw_.set(kHalfCycle);
        edge_.init();
    }

    void render(u32 frequency, u32 pw, i32 waveshape, i32* out) {
        if (frequency > kMaxFrequency) frequency = kMaxFrequency;
        pw = frequency >= kMaxFrequency ? kHalfCycle : constrain_pulse_width(pw, frequency);
        if (pw != pw_.value) pw_.set(pw);
        edge_.prepare(frequency_, frequency);
        Ramp fm(static_cast<i32>(frequency_), static_cast<i32>(frequency));
        Ramp shape(waveshape_, waveshape);
        i32 next_sample = next_sample_;
        for (unsigned i = 0; i < kChunk; ++i) {
            i32 this_sample = next_sample;
            next_sample = 0;
            const u32 f = static_cast<u32>(fm.next());
            const i32 triangle_amount = shape.next();
            const i32 notch_amount = kOne31 - triangle_amount;
            const u32 previous = phase_;
            phase_ += f;
            // Plaits' phase passes 1.0 here; the wrap is handled once the pw edge is.
            const bool beyond_one = wrap_pending_ || phase_ < previous;
            if (!high_ && (beyond_one || phase_ >= pw_.value)) {
                const i32 step = mul(pw_.slope_step(f), triangle_amount);
                const i32 notch = mul(kNotchTop - static_cast<i32>(pw_.value >> 2), notch_amount);
                const i32 t = previous_pw_ == pw_.value ? edge_.at(phase_ - pw_.value, f)
                    : ratio(phase_ - pw_.value, previous_pw_ - pw_.value + f);
                this_sample += mul(notch, this_blep(t));
                next_sample += mul(notch, next_blep(t));
                this_sample -= mul(step, this_integrated_blep(t));
                next_sample -= mul(step, next_integrated_blep(t));
                high_ = true;
                wrap_pending_ = beyond_one;
            } else if (beyond_one) {
                const i32 step = mul(pw_.slope_step(f), triangle_amount);
                const i32 notch = mul(kNotchTop, notch_amount);
                const i32 t = edge_.at(phase_, f);
                this_sample -= mul(notch, this_blep(t));
                next_sample -= mul(notch, next_blep(t));
                this_sample += mul(step, this_integrated_blep(t));
                next_sample += mul(step, next_integrated_blep(t));
                high_ = false;
                wrap_pending_ = false;
            }
            next_sample += naive(phase_, triangle_amount, notch_amount);
            previous_pw_ = pw_.value;
            out[i] = mul(this_sample - kOne29, kInverseNotchTop);
        }
        frequency_ = static_cast<u32>(fm.value);
        waveshape_ = shape.value;
        next_sample_ = next_sample;
    }

 private:
    static const i32 kNotchTop = 1288490189;         // 1 + kVariableSawNotchDepth (0.2), Q30
    static const i32 kInverseNotchTop = 1789569707;  // 1 / 1.2, Q31

    i32 naive(u32 phase, i32 triangle_amount, i32 notch_amount) const {
        if (wrap_pending_) return mul(kNotchTop, notch_amount);  // Plaits' phase is past 1.0
        const bool rising = phase < pw_.value;
        const i32 notch_saw = rising ? static_cast<i32>(phase >> 2) : kNotchTop;
        const i32 triangle = rising ? pw_.rising(phase) : pw_.falling(phase);
        return mul(notch_saw, notch_amount) + mul(triangle, triangle_amount);
    }

    u32 phase_;
    i32 next_sample_;
    u32 previous_pw_;
    bool high_;
    bool wrap_pending_;
    u32 frequency_;
    i32 waveshape_;
    PulseWidth pw_;
    EdgeTimer edge_;
};
}  // namespace weave
