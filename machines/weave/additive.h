#pragma once
// Plaits' AdditiveEngine (plaits/dsp/engine/additive_engine.cc) with its
// HarmonicOscillator (plaits/dsp/oscillator/harmonic_oscillator.h), in fixed
// point.
#include "engines.h"

namespace weave {
// Plaits' AdditiveEngine, "harmonic oscillator". OUT: the first 24 harmonics;
// AUX: harmonics 1, 2, 3, 4, 6, 8, 10 and 12, an organ's drawbars. TIMBRE
// moves the spectrum's peak, MORPH narrows it, HARMONICS ripples it with
// bumps. Each chunk filters every amplitude toward its gain and normalizes
// the set, as Plaits does once per render. An output that is not heard is
// neither updated nor summed, and partials above the highest one that
// reaches -90 dB are left out.
class AdditiveEngine {
 public:
    void init() {
        phase_ = 0;
        frequency_ = 0;
        for (unsigned k = 0; k < kPartials; ++k) amplitude_[k] = level_[k] = drive_[k] = 0;
        settled_ = false;
        settled_frequency_ = 0;
        settled_wanted_ = 0;
        top_[0] = top_[1] = top_[2] = 0;
        harmonics_ = -1;  // controls are never negative: the first block computes the drives
    }

    void prepare(const Controls& c, u32) {
        // The drives depend on these controls alone.
        if (c.harmonics == harmonics_ && c.timbre == timbre_ && c.morph == morph_) return;
        harmonics_ = c.harmonics;
        timbre_ = c.timbre;
        morph_ = c.morph;
        const i32 raw_slope = mul(kOne31 - mul(c.harmonics, 1288490189), c.morph);  // (1 - 0.6 harmonics) morph
        const i32 cube = mul(mul(raw_slope, raw_slope), raw_slope);
        const i32 slope = 5368709 + mul(cube, 1068373115);  // 0.01 + 1.99 raw_slope^3, Q29
        const i32 bumps = mul(c.harmonics, c.harmonics);    // 16 harmonics^2, Q27
        static const u32 kMain[24] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23};
        static const u32 kOrgan[8] = {24, 25, 26, 27, 29, 31, 33, 35};
        const bool main = drives(c.timbre, slope, bumps, 24, kMain, drive_);
        const bool organ = drives(c.timbre, slope, bumps, 8, kOrgan, drive_);
        if (main || organ) settled_ = false;
    }

    void render(unsigned, u32 f0, i32* out, i32* aux, bool want_out, bool want_aux) {
        const u32 frequency = f0 > 0x7fffffffu ? 0x7fffffffu : f0;  // HarmonicOscillator's 0.5
        const u32 wanted = (want_out ? 1u : 0u) | (want_aux ? 2u : 0u);
        const unsigned first = want_out ? 0 : 24, last = want_aux ? kPartials : 24;
        i32 moved[kPartials], step[kPartials];
        const i32* levels = level_;
        bool ramping = false;
        // Once the filter and the normalization reach their fixed point, at a
        // steady pitch, every chunk repeats the last: nothing to update.
        if (!settled_ || frequency != settled_frequency_ || wanted != settled_wanted_) {
            const bool main = want_out && update(amplitude_, drive_, 24);
            const bool organ = want_aux && update(amplitude_ + 24, drive_ + 24, 12);
            // Each partial's level: its amplitude, faded out toward Nyquist,
            // Q26. Plaits ramps the levels across the chunk. Here only a large
            // change does, a new note's or a jump of a control's: a small one
            // holds the ramp's middle for the chunk, 16 times fewer updates.
            bool moving = false;
            i32 largest = 0;
            u32 fk = 0;
            for (unsigned b = want_out ? 0 : 2; b < (want_aux ? 3u : 2u); ++b) {
                if (b == 2) fk = 0;  // AUX counts its harmonics from 1 again
                top_[b] = 0;
                for (unsigned p = 0; p < 12; ++p) {
                    const unsigned k = 12 * b + p;
                    fk = fk >= kHalfCycle ? kHalfCycle : fk + frequency;
                    const i32 fade = fk >= kHalfCycle ? 0 : kOne31 - static_cast<i32>(fk);  // 1 - 2 f k
                    const i32 target = mul(amplitude_[k], fade) >> 2;
                    const i32 change = target - level_[k];
                    moved[k] = level_[k];
                    step[k] = change / static_cast<i32>(kChunk);
                    moving = moving || change != 0;
                    largest = maximum(largest, absolute(change));
                    if (maximum(level_[k], target) >= kAudible) top_[b] = p + 1;
                    level_[k] = target;
                }
            }
            ramping = largest >= kLargeChange;
            if (!ramping)
                for (unsigned k = first; k < last; ++k) moved[k] += step[k] * (kChunk / 2);
            levels = moved;
            settled_ = !main && !organ && !moving;
            settled_frequency_ = frequency;
            settled_wanted_ = wanted;
        }
        Ramp fm(static_cast<i32>(frequency_), static_cast<i32>(frequency));
        for (unsigned i = 0; i < kChunk; ++i) {
            phase_ += static_cast<u32>(fm.next());
            if (ramping)
                for (unsigned k = first; k < last; ++k) moved[k] += step[k];
            const i32 x = sine(phase_) * 2;  // sin, Q31: y_{k+1} = 2 x y_k - y_{k-1}
            // Harmonics 1 to 12 start from y_0 = 1 and y_1 = x (Chebyshev
            // polynomials of x); 13 to 24 restart from two sines of their own.
            i32 o = 0;
            if (want_out) {
                o = chebyshev(levels, top_[0], x);
                if (top_[1]) o += partials(levels + 12, top_[1], x, sine(phase_ * 12u + (1u << 30)) * 2, sine(phase_ * 13u) * 2);
            }
            out[i] = o;
            aux[i] = want_aux ? chebyshev(levels + 24, top_[2], x) : 0;
        }
        frequency_ = static_cast<u32>(fm.value);
    }

 private:
    static const unsigned kPartials = 36;  // 24 on OUT, 12 slots on AUX (four always silent)
    static const i32 kPole = 2147484;      // ONE_POLE coefficient 0.001, Q31
    static const i32 kAudible = 2048;      // a partial's level at -90 dB, Q26
    static const i32 kLargeChange = 65536;  // a level's change in a chunk at -60 dB, Q26

    // Plaits' UpdateAmplitudes up to its one-pole: each partial's gain times
    // the filter's 0.001, Q28. The spectrum peaks at a centre TIMBRE moves
    // across the count harmonics and falls off by slope per harmonic; the
    // bump factor 1 + Sine(0.25 + order bumps) ripples it.
    // Returns whether any drive changed.
    static bool drives(i32 centroid, i32 slope, i32 bumps, unsigned count, const u32* slots, i32* drive) {
        // With margin = (1 / slope - 1) / (1 + bumps) and centre = centroid
        // (n + margin) - margin / 2, slope times a harmonic's distance from
        // the centre is slope (i - centroid n) - (centroid - 1/2) k, where
        // k = (1 - slope) / (1 + bumps) lies within -1..1: no large quotient.
        const i32 rest = kOne29 - slope;                       // 1 - slope, Q29
        const u32 base = (1u << 27) + static_cast<u32>(bumps);  // 1 + bumps, Q27
        const i32 k = over(static_cast<u32>(absolute(rest)) >> 2, reciprocal(base));  // Q30
        const i32 lean = mul(centroid - kOne30, rest < 0 ? -k : k) >> 6;  // Q24
        const i32 middle = mul(centroid, (static_cast<i32>(count) - 1) << 26);  // centroid n, Q26
        i32 v[24];
        i32 largest = 0;
        for (unsigned i = 0; i < count; ++i) {
            const i32 order = absolute(mul(slope, (static_cast<i32>(i) << 26) - middle) - lean);  // Q24
            v[i] = 0;
            if (order < (1 << 24)) {  // beyond 1 the gain is 0
                const i32 o = order << 7;  // Q31
                const i32 w = kOne31 - o;
                const u32 b = (static_cast<u32>(mul(o, bumps)) << 5) + (1u << 30);  // 0.25 + order bumps, Q32
                v[i] = mul(mul(w, w), kOne30 + sine(b));  // (1 - order)^2 (1 + Sine(b)) / 2, Q31
                largest = maximum(largest, v[i]);
            }
        }
        // gain = 4096 v^4, so 0.001 gain = 0.512 v^4, Q28. Where bumps null
        // the peak the gains can be tiny; the fourth power is taken at the
        // group's own scale, and the drives keep at least 16 bits: below
        // that the group is scaled up as a whole. Its normalized shape is
        // the same, and the one-pole settles at most 1.5 times faster.
        const u32 sv = largest ? static_cast<u32>(clz32(static_cast<u32>(largest))) - 1 : 0;
        i32 scaled[24];
        i32 top = 0;
        for (unsigned i = 0; i < count; ++i) {
            const i32 u = v[i] << sv, u2 = mul(u, u);
            scaled[i] = mul(mul(u2, u2), 1099511628);  // times 2^(4 sv)
            top = maximum(top, scaled[i]);
        }
        const i32 room = top ? 15 - static_cast<i32>(clz32(static_cast<u32>(top))) : 0;  // top keeps 2^16
        const i32 shift = minimum(static_cast<i32>(4 * sv), maximum(room, 0));
        bool changed = false;
        for (unsigned i = 0; i < count; ++i) {
            const i32 d = scaled[i] >> shift;
            changed = changed || d != drive[slots[i]];
            drive[slots[i]] = d;
        }
        return changed;
    }

    // The one-pole toward each gain, then the group normalized to its sum
    // plus 0.001, as Plaits' UpdateAmplitudes ends. Amplitudes Q28. Returns
    // whether any amplitude changed.
    static bool update(i32* amplitude, const i32* drive, unsigned count) {
        u32 sum = 16777;  // 0.001, Q24: the group can sum to about 100 before normalizing
        i32 before[24];
        for (unsigned k = 0; k < count; ++k) {
            before[k] = amplitude[k];
            amplitude[k] += drive[k] - mul(amplitude[k], kPole);
            sum += static_cast<u32>(amplitude[k]) >> 4;
        }
        // amplitude / sum in Q28 is mul(amplitude, scale) 2^(shift - 7).
        const Reciprocal r = reciprocal(sum);
        const i32 shift = static_cast<i32>(r.shift) - 7;
        bool changed = false;
        for (unsigned k = 0; k < count; ++k) {
            const i32 q = mul(amplitude[k], r.scale), a = shift >= 0 ? q << shift : q >> -shift;
            changed = changed || a != before[k];
            amplitude[k] = a;
        }
        return changed;
    }

    // Twelve partials y_1..y_12 of the recurrence y_{k+1} = 2 x y_k - y_{k-1}
    // that HarmonicOscillator steps through from y_0 and y_1, weighted by
    // their levels and summed backwards by Clenshaw's recurrence: one
    // multiply a partial instead of two. x, y_0 and y_1 Q31; levels Q26,
    // summing to at most 1, so the partial sums b stay within +-12. Q29.
    // Only the first count levels are summed; the rest are silent.
    static i32 partials(const i32* level, unsigned count, i32 x, i32 y0, i32 y1) {
        i32 b1, b2;
        clenshaw(level, count, x, b1, b2);
        return (mul(y1, b1) - mul(y0, b2)) * 8;
    }
    // The same from y_0 = 1 and y_1 = x: Chebyshev polynomials of x.
    static i32 chebyshev(const i32* level, unsigned count, i32 x) {
        i32 b1, b2;
        clenshaw(level, count, x, b1, b2);
        return (mul(x, b1) - b2) * 8;
    }
    static void clenshaw(const i32* level, unsigned count, i32 x, i32& b1, i32& b2) {
        b1 = b2 = 0;
        for (int k = static_cast<int>(count) - 1; k >= 0; --k) {
            const i32 b = level[k] + mul(x, b1) * 2 - b2;
            b2 = b1;
            b1 = b;
        }
    }

    u32 phase_, frequency_;
    i32 amplitude_[kPartials];  // UpdateAmplitudes' state, normalized per group, Q28
    i32 level_[kPartials];      // the oscillators' interpolated levels, Q26
    bool settled_;              // the last update changed nothing, at settled_frequency_
    u32 settled_frequency_;
    u32 settled_wanted_;        // the outputs it settled for
    u32 top_[3];                // per batch of 12, how many partials up to the highest sounding
    // Per block.
    i32 drive_[kPartials];
    i32 harmonics_, timbre_, morph_;  // the controls the drives were computed for
};
}  // namespace weave
