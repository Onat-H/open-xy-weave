#pragma once
// Plaits' GrainEngine (plaits/dsp/engine/grain_engine.cc) with its
// GrainletOscillator and ZOscillator, in fixed point. Their carrier shape,
// bleed and Z mode hold for a chunk (the engine steps them toward their
// targets over a block), so their divisions happen once per chunk.
#include "engines.h"

namespace weave {
// stmlib's OnePole as a high-pass DC blocker, its frequency set FREQUENCY_DIRTY.
struct DcBlocker {
    i32 g, gi, state;  // tan(pi f) and 1 / (1 + g), Q31; state Q29

    void init() {
        set(42949673);  // 0.01
        state = 0;
    }
    void set(u32 f) {
        const i32 f31 = static_cast<i32>(f >> 1);
        const i32 k = 1686629713 + mul(mul(f31, f31), 1554790336) * 4;  // pi + 0.3736 pi^3 f^2, Q29
        g = mul(f31, k) * 4;
        const i32 half = over(1u << 31, reciprocal((1u << 31) + static_cast<u32>(g)));  // 1 / (1 + g), Q30
        gi = half >= kOne30 ? kOne31 : half * 2;
    }
    i32 process(i32 in) {
        const i32 lp = mul(mul(g, in) + state, gi);
        state = mul(g, in - lp) + lp;
        return in - lp;
    }
};

// A grainlet's carrier shape and bleed for a chunk.
struct GrainShape {
    u32 segment;        // carrier shape * 3, integral
    i32 scale;          // segments 0 and 2: the phase's gain, Q26
    u32 breakpoint;     // segment 1, Q32
    Reciprocal below, above;
    i32 bleed;          // Q30
    i32 normal;         // 1 / (1 + bleed), Q31
};

inline GrainShape grain_shape(i32 shape, i32 bleed) {
    GrainShape g;
    const i32 three = mul(shape, 1610612736);  // shape * 3 / 4, Q31
    g.segment = static_cast<u32>(three >> 29);
    const i32 fraction = (three & ((1 << 29) - 1)) << 2;
    const i32 t = g.segment == 2 ? fraction : kOne31 - fraction;
    const i32 cube = mul(mul(t, t), t);
    g.scale = g.segment == 0 ? (1 << 26) + mul(cube, 1006632960)   // 1 + 15 t^3
                             : (1 << 25) + mul(cube, 973078528);   // 0.5 + 14.5 t^3
    g.breakpoint = static_cast<u32>(2147484 + mul(cube, 1071594209)) << 1;  // 0.001 + 0.499 t^3
    if (g.segment == 1) {
        g.below = reciprocal(g.breakpoint);
        g.above = reciprocal(0u - g.breakpoint);
    }
    g.bleed = bleed >> 1;
    const i32 half = over(1u << 31, reciprocal((1u << 31) + static_cast<u32>(bleed)));
    g.normal = half >= kOne30 ? kOne31 : half * 2;
    return g;
}

// Plaits' GrainletOscillator: a shaped carrier windows a formant sine,
// restarted with the carrier.
class GrainletOscillator {
 public:
    void init() {
        carrier_phase_ = 0;
        formant_phase_ = 0;
        next_sample_ = 0;
        carrier_frequency_ = 0;
        formant_frequency_ = 0;
        edge_.init();
    }

    void render(u32 carrier_frequency, u32 formant_frequency, const GrainShape& shape, i32* out) {
        if (carrier_frequency > kMaxFrequency / 2) carrier_frequency = kMaxFrequency / 2;
        if (formant_frequency > kMaxFrequency) formant_frequency = kMaxFrequency;
        edge_.prepare(carrier_frequency_, carrier_frequency);
        Ramp carrier(static_cast<i32>(carrier_frequency_), static_cast<i32>(carrier_frequency));
        Ramp formant(static_cast<i32>(formant_frequency_), static_cast<i32>(formant_frequency));
        i32 next_sample = next_sample_;
        u32 carrier_phase = carrier_phase_, formant_phase = formant_phase_;
        for (unsigned i = 0; i < kChunk; ++i) {
            i32 this_sample = next_sample;
            next_sample = 0;
            const u32 f0 = static_cast<u32>(carrier.next()), f1 = static_cast<u32>(formant.next());
            const u32 previous = carrier_phase;
            carrier_phase += f0;
            if (carrier_phase < previous) {
                const i32 reset_time = edge_.at(carrier_phase, f0);
                const u32 late = static_cast<u32>(mul(static_cast<i32>(f1), kOne31 - reset_time));
                const i32 before = grainlet(0xffffffffu, formant_phase + late, shape);
                const i32 discontinuity = grainlet(0, 0, shape) - before;
                this_sample += mul(discontinuity, this_blep(reset_time));
                next_sample += mul(discontinuity, next_blep(reset_time));
                formant_phase = static_cast<u32>(mul(static_cast<i32>(f1), reset_time));
            } else {
                formant_phase += f1;
            }
            next_sample += grainlet(carrier_phase, formant_phase, shape);
            out[i] = this_sample >> 1;
        }
        carrier_phase_ = carrier_phase;
        formant_phase_ = formant_phase;
        carrier_frequency_ = static_cast<u32>(carrier.value);
        formant_frequency_ = static_cast<u32>(formant.value);
        next_sample_ = next_sample;
    }

 private:
    // Plaits' Carrier: the phase bent by the shape's segment, through a sine
    // raised to 0..0.5. Q30.
    static i32 carrier(u32 phase, const GrainShape& g) {
        u32 bent;
        if (g.segment == 0) {
            const i32 p = mul(static_cast<i32>(phase >> 1), g.scale);  // Q26
            bent = (p >= (1 << 26) ? 0u : static_cast<u32>(p) << 6) + (3u << 30);
        } else if (g.segment == 1) {
            bent = phase < g.breakpoint ? static_cast<u32>(over(phase, g.below)) << 1
                                        : (1u << 31) + (static_cast<u32>(over(phase - g.breakpoint, g.above)) << 1);
            bent += 3u << 30;
        } else {
            const i32 p = mul(static_cast<i32>(phase >> 1), g.scale);  // Q26
            bent = p >= (1 << 25) ? 3u << 30 : (1u << 30) + (static_cast<u32>(p) << 6);
        }
        return (sine(bent) + kOne30) >> 2;
    }
    // carrier * (formant + bleed) / (1 + bleed), Q30.
    static i32 grainlet(u32 carrier_phase, u32 formant_phase, const GrainShape& g) {
        const i32 windowed = mul(carrier(carrier_phase, g), sine(formant_phase) + g.bleed);  // Q29
        return mul(windowed, g.normal) * 2;
    }

    u32 carrier_phase_, formant_phase_;
    i32 next_sample_;
    u32 carrier_frequency_, formant_frequency_;
    EdgeTimer edge_;
};

// The Z oscillator's mode (HARMONICS) and shape (MORPH) for a chunk.
struct ZShape {
    i32 offset;        // Q29
    u32 phase_shift;   // Q32
    bool low;          // shape below 0.5
    i32 amount;        // low: shape * 2, Q31; high: shape / 2 as a Q32 phase
};

inline ZShape z_shape(i32 mode, i32 shape) {
    ZShape z;
    if (mode < 715112613) {  // 0.333
        z.offset = kOne29;
        z.phase_shift = (1u << 30) + static_cast<u32>(mode) * 3u;  // 0.25 + 1.5 mode
    } else {
        z.phase_shift = 3219077988u - static_cast<u32>(mul(mode - 708669604, 1610612736)) * 2u;  // 0.7495 - 0.75 (mode - 0.33)
        z.offset = mode < 1430225226 ? -(sine(z.phase_shift) >> 1) : 536871;  // -Sine(shift), or 0.001
    }
    z.low = shape < kOne30;
    z.amount = z.low ? shape * 2 : shape;
    return z;
}

// Plaits' ZOscillator: a formant sine, reset twice a carrier cycle and
// faded by a falling ramp, through a carrier contour.
class ZOscillator {
 public:
    void init() {
        carrier_phase_ = 0;
        discontinuity_phase_ = 0;
        formant_phase_ = 0;
        next_sample_ = 0;
        carrier_frequency_ = 0;
        formant_frequency_ = 0;
        edge_.init();
    }

    void render(u32 carrier_frequency, u32 formant_frequency, const ZShape& shape, i32* out) {
        if (carrier_frequency > kMaxFrequency / 2) carrier_frequency = kMaxFrequency / 2;
        if (formant_frequency > kMaxFrequency) formant_frequency = kMaxFrequency;
        edge_.prepare(carrier_frequency_ * 2, carrier_frequency * 2);
        Ramp carrier(static_cast<i32>(carrier_frequency_), static_cast<i32>(carrier_frequency));
        Ramp formant(static_cast<i32>(formant_frequency_), static_cast<i32>(formant_frequency));
        i32 next_sample = next_sample_;
        for (unsigned i = 0; i < kChunk; ++i) {
            i32 this_sample = next_sample;
            next_sample = 0;
            const u32 f0 = static_cast<u32>(carrier.next()), f1 = static_cast<u32>(formant.next());
            const u32 previous_discontinuity = discontinuity_phase_, previous_carrier = carrier_phase_;
            discontinuity_phase_ += f0 * 2;
            carrier_phase_ += f0;
            const bool beyond = carrier_phase_ < previous_carrier;  // Plaits' carrier phase passed 1.0
            if (discontinuity_phase_ < previous_discontinuity) {
                const i32 reset_time = edge_.at(discontinuity_phase_, f0 * 2);
                const u32 late = static_cast<u32>(mul(static_cast<i32>(f1), kOne31 - reset_time));
                const i32 before = z(beyond ? 0xffffffffu : 1u << 31, 0xffffffffu, formant_phase_ + late, shape);
                const i32 discontinuity = z(beyond ? 0u : 1u << 31, 0, 0, shape) - before;
                this_sample += mul(discontinuity, this_blep(reset_time));
                next_sample += mul(discontinuity, next_blep(reset_time));
                formant_phase_ = static_cast<u32>(mul(static_cast<i32>(f1), reset_time));
                if (beyond && carrier_phase_ != 0) carrier_phase_ = discontinuity_phase_ >> 1;
            } else {
                formant_phase_ += f1;
            }
            next_sample += z(carrier_phase_, discontinuity_phase_, formant_phase_, shape);
            out[i] = this_sample;
        }
        carrier_frequency_ = static_cast<u32>(carrier.value);
        formant_frequency_ = static_cast<u32>(formant.value);
        next_sample_ = next_sample;
    }

 private:
    // Plaits' Z, Q29.
    static i32 z(u32 c, u32 d, u32 f, const ZShape& s) {
        i32 ramp_down = sine((d >> 1) + (1u << 30)) + kOne30;  // 0.5 (1 + Sine(d / 2 + 0.25)), Q31
        const i32 discontinuity = sine(f + s.phase_shift) >> 1;
        i32 contour;
        if (s.low) {
            if (c >= (1u << 31)) ramp_down = mul(ramp_down, s.amount);
            contour = kOne30 + mul(sine(c + (1u << 30)) - kOne30, s.amount);
        } else {
            contour = sine(c + static_cast<u32>(s.amount));
        }
        const i32 value = mul(ramp_down, s.offset + discontinuity) - s.offset;  // Q29
        return mul(value, contour) * 2;
    }

    u32 carrier_phase_, discontinuity_phase_, formant_phase_;
    i32 next_sample_;
    u32 carrier_frequency_, formant_frequency_;
    EdgeTimer edge_;
};

// Plaits' GrainEngine, "granular formant oscillator". OUT: two grainlets,
// windowed formant sines, at a formant set by TIMBRE and a second one
// HARMONICS away, the carrier shaped by MORPH; below the middle HARMONICS
// also bleeds the carrier through. AUX: the Z oscillator, its formant TIMBRE
// above the note, its mode HARMONICS, its contour MORPH.
class GrainEngine {
 public:
    void init() {
        a4_ = kA4;
        grainlet_[0].init();
        grainlet_[1].init();
        z_oscillator_.init();
        dc_blocker_[0].init();
        dc_blocker_[1].init();
        primed_ = false;
    }

    void prepare(const Controls& c, u32 f0) {
        if (f0 > kMaxFrequency) f0 = kMaxFrequency;
        formant_ = transposition(mul(c.timbre, 84 << 16) - 45 * 65536);  // note 24 + 84 timbre, from A4
        a4_ = kA4 << c.rate_shift;  // a pitch in Hz: twice the cycles at half the rate
        ratio_ = transposition(mul(c.harmonics, 48 << 16) - 24 * 65536);  // -24 + 48 harmonics semitones
        cutoff_ = transposition(mul(c.timbre, 96 << 16));                 // the note + 96 timbre semitones
        const i32 bleed = c.harmonics < kOne30 ? kOne31 - c.harmonics * 2 : 0;
        // max(1 - 24 f0, 0), on the note's own frequency at either rate.
        const u32 note = f0 >> c.rate_shift;
        const i32 reach = note >= 178956971u ? 0 : kOne31 - static_cast<i32>(note) * 12;
        shape_.retarget(708669604 + mul(c.morph - 708669604, reach), !primed_);  // 0.33 + (morph - 0.33) reach
        bleed_.retarget(bleed + mul(bleed, kOne31 - bleed), !primed_);         // bleed (2 - bleed)
        mode_.retarget(c.harmonics, !primed_);
        contour_.retarget(c.morph, !primed_);
        const u32 dc = static_cast<u32>(mul(static_cast<i32>(f0), 644245094));  // 0.3 f0
        dc_blocker_[0].set(dc);
        dc_blocker_[1].set(dc);
        primed_ = true;
    }

    void render(unsigned chunk, u32 f0, i32* out, i32* aux, bool, bool want_aux) {
        const GrainShape grain = grain_shape(shape_.value(chunk), bleed_.value(chunk));
        const u32 formant = transpose(a4_, formant_);
        grainlet_[0].render(f0, formant, grain, out);
        grainlet_[1].render(f0, transpose(formant, ratio_), grain, aux);
        for (unsigned i = 0; i < kChunk; ++i) out[i] = dc_blocker_[0].process(out[i] + aux[i]);
        if (!want_aux) {
            for (unsigned i = 0; i < kChunk; ++i) aux[i] = 0;
            return;
        }
        z_oscillator_.render(f0, transpose(f0, cutoff_), z_shape(mode_.value(chunk), contour_.value(chunk)), aux);
        for (unsigned i = 0; i < kChunk; ++i) aux[i] = dc_blocker_[1].process(aux[i]);
    }

 private:
    GrainletOscillator grainlet_[2];
    ZOscillator z_oscillator_;
    DcBlocker dc_blocker_[2];
    bool primed_;
    // Per block.
    Transposition formant_, ratio_, cutoff_;
    u32 a4_;
    BlockRamp shape_, bleed_, mode_, contour_;
};
}  // namespace weave
