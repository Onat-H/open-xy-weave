#pragma once
// Plaits' WavetableEngine (plaits/dsp/engine/wavetable_engine.cc) and the
// Differentiator and InterpolateWaveHermite of
// plaits/dsp/oscillator/wavetable_oscillator.h, in fixed point.
#include "engines.h"

namespace weave {
// stmlib's InterpolateWaveHermite of four neighbouring samples (Q14) at a
// Q31 fraction, Q14. Neighbouring samples of Plaits' integrated waves
// differ by at most 1024 (2^24 in Q14), so every intermediate stays small.
inline i32 hermite(const i32* t, i32 f) {
    const i32 xm1 = t[0], x0 = t[1], x1 = t[2], x2 = t[3];
    const i32 c = (x1 - xm1) >> 1;
    const i32 v = x0 - x1;
    const i32 w = c + v;
    const i32 a = w + v + ((x2 - x0) >> 1);
    const i32 b_neg = w + a;
    return mul(mul(mul(a, f) - b_neg, f) + c, f) + x0;
}

// The eight waves around a point of the terrain: two banks' 2 x 2 cells.
struct Corners {
    u32 offset[8];  // in kIntegratedWaves: x0y0 x1y0 x0y1 x1y1 of the near bank, then the far bank
    i32 xf, yf, zf; // Q31

    void set(i32 x, i32 y, i32 z) {
        xf = (x & ((1 << 28) - 1)) << 3;
        yf = (y & ((1 << 28) - 1)) << 3;
        zf = (z & ((1 << 28) - 1)) << 3;
        const u32 cell = static_cast<u32>(x >> 28) + 8 * static_cast<u32>(y >> 28);
        // Banks 0 1 2 3, then 3 2 1 0 again.
        const u32 z0 = static_cast<u32>(z >> 28), z1 = z0 + 1;
        const u32 banks[2] = {z0 >= 4 ? 7 - z0 : z0, z1 >= 4 ? 7 - z1 : z1};
        for (u32 b = 0; b < 2; ++b) {
            const u32 at = cell + 64 * banks[b];
            offset[4 * b] = kWaveOffset[at];
            offset[4 * b + 1] = kWaveOffset[at + 1];
            offset[4 * b + 2] = kWaveOffset[at + 8];
            offset[4 * b + 3] = kWaveOffset[at + 9];
        }
    }
    // Sample i of every wave, blended in x, then y, then z (Plaits blends
    // the eight Hermite readings in that order; the blend is linear, so
    // blending the samples first is the same), Q14.
    i32 blend(u32 i) const {
        const i16* const t = kIntegratedWaves + i;
        const i32 a = t[offset[0]] * 16384, b = t[offset[1]] * 16384, c = t[offset[2]] * 16384, d = t[offset[3]] * 16384;
        const i32 e = t[offset[4]] * 16384, f = t[offset[5]] * 16384, g = t[offset[6]] * 16384, h = t[offset[7]] * 16384;
        const i32 ab = a + mul(b - a, xf), cd = c + mul(d - c, xf), ef = e + mul(f - e, xf), gh = g + mul(h - g, xf);
        const i32 near = ab + mul(cd - ab, yf), far = ef + mul(gh - ef, yf);
        return near + mul(far - near, zf);
    }
};

// A coordinate's integral part with its fraction pulled toward the nearer
// end, by quantization (Plaits' Clamp(fraction, 16)). Q28, as the coordinates.
inline i32 sharpen(i32 v, i32 quantization) {
    const i32 fraction = (v & ((1 << 28) - 1)) << 3;  // Q31
    const i32 d = fraction - kOne30;
    const i32 steep = d >= (1 << 26) ? kOne31 : d <= -(1 << 26) ? 0 : d * 16 + kOne30;
    return (v & ~((1 << 28) - 1)) + ((fraction + mul(quantization, steep - fraction)) >> 3);
}

// x 2^e, saturating.
inline i32 shifted(i32 x, u32 e) {
    const i32 limit = kOne31 >> e;
    return x > limit ? kOne31 : x < -limit ? -kOne31 : x * (1 << e);
}

// Plaits' WavetableEngine, "8x8x3 wave terrain": 192 integrated
// single-cycle waves in four banks of 8 x 8 (the fourth reshuffles the other
// three). TIMBRE and MORPH move along a bank's rows and columns, HARMONICS
// through the banks, then back through them in reverse, stepping from wave
// to wave instead of blending. Each wave is read by Hermite interpolation,
// blended trilinearly and differentiated. AUX: OUT quantized to 32 levels.
class WavetableEngine {
 public:
    static const u32 kWaveSize = 128;

    // settle: start the smoothed controls at their first values, as a
    // running Plaits holds them, rather than gliding up from 0 at every note
    // (the comparison with upstream, which starts its engines fresh, does not).
    void init(bool settle) {
        settle_ = settle;
        phase_ = 0;
        x_pre_ = y_pre_ = z_pre_ = 0;
        x_ = y_ = z_ = 0;
        previous_x_ = previous_y_ = previous_z_ = 0;
        previous_f0_ = kA0;
        previous_ = 0;
        cached_ = false;
        lp_ = 0;
        gain_ = gain_of(kA0);
        gain_f0_ = kA0;
        controls_.harmonics = controls_.timbre = controls_.morph = 0;
    }

    void prepare(const Controls& c, u32) { controls_ = c; }

    void render(unsigned, u32 f0, i32* out, i32* aux, bool, bool) {
        f0 = clampu(f0, kMinFrequency, kMaxFrequency);
        if (settle_) {
            x_pre_ = mul(controls_.timbre, 1879021348);
            y_pre_ = mul(controls_.morph, 1879021348);
            z_pre_ = mul(controls_.harmonics, 1879021348);
            const i32 above = z_pre_ - 3 * (1 << 28);
            const i32 q = above <= 0 ? 0 : above >= (1 << 28) ? kOne31 : above << 3;
            x_ = previous_x_ = sharpen(x_pre_, q);
            y_ = previous_y_ = sharpen(y_pre_, q);
            z_ = previous_z_ = sharpen(z_pre_, q);
            previous_f0_ = f0;
            settle_ = false;
        }
        // Plaits smooths its controls once per render: TIMBRE and MORPH by
        // 0.2, HARMONICS by 0.05; each times 6.9999, Q28.
        x_pre_ += mul(mul(controls_.timbre, 1879021348) - x_pre_, 429496730);
        y_pre_ += mul(mul(controls_.morph, 1879021348) - y_pre_, 429496730);
        z_pre_ += mul(mul(controls_.harmonics, 1879021348) - z_pre_, 107374182);
        // Past the third bank the waves quantize: blends sharpen to steps,
        // and the per-sample smoothing of the coordinates slows.
        const i32 above = z_pre_ - 3 * (1 << 28);
        const i32 quantization = above <= 0 ? 0 : above >= (1 << 28) ? kOne31 : above << 3;
        i32 coefficient = 214748365;  // min(max(2 f0 (4 - 3 quantization), 0.01), 0.1)
        if (f0 < (1u << 28)) coefficient = clamp(mul(static_cast<i32>(f0), kOne31 - mul(quantization, 1610612736)) * 4,
                                                 21474836, 214748365);
        Ramp x(previous_x_, sharpen(x_pre_, quantization));
        Ramp y(previous_y_, sharpen(y_pre_, quantization));
        Ramp z(previous_z_, sharpen(z_pre_, quantization));
        Ramp frequency(static_cast<i32>(previous_f0_), static_cast<i32>(f0));
        // The gain (0.95 - f0) / (131072 f0) that undoes the derivative's
        // scaling with frequency; Plaits computes it each sample from the
        // ramped f0, the port ramps it across the chunk instead.
        const Gain from = gain_;
        if (f0 != gain_f0_) {
            gain_ = gain_of(f0);
            gain_f0_ = f0;
        }
        const u32 e = gain_.exponent > from.exponent ? gain_.exponent : from.exponent;
        Ramp gain(from.mantissa >> (e - from.exponent), gain_.mantissa >> (e - gain_.exponent));

        // Where the coordinates have come to rest (no ramp, their per-sample
        // one-poles stalled) the blend of the eight waves is one fixed wave:
        // it is blended once into blended_ and read from there.
        const bool still = x.step == 0 && y.step == 0 && z.step == 0 && mul(x.value - x_, coefficient) == 0 &&
                           mul(y.value - y_, coefficient) == 0 && mul(z.value - z_, coefficient) == 0;
        if (still && !(cached_ && x_ == key_[0] && y_ == key_[1] && z_ == key_[2])) {
            Corners corners;
            corners.set(x_, y_, z_);
            for (u32 k = 0; k < kWaveSize + 3; ++k) blended_[k] = corners.blend(k);
            key_[0] = x_;
            key_[1] = y_;
            key_[2] = z_;
            cached_ = true;
        }
        for (unsigned i = 0; i < kChunk; ++i) {
            const u32 f = static_cast<u32>(frequency.next());
            const i32 cutoff = f >= (1u << 25) ? kOne31 : static_cast<i32>(f << 6);  // min(128 f0, 1)
            phase_ += f;
            const u32 p = phase_ >> 25;  // 128 samples a wave
            const i32 pf = static_cast<i32>((phase_ << 7) >> 1);
            i32 mix;
            if (still) {
                mix = hermite(blended_ + p, pf);
            } else {
                x_ += mul(x.next() - x_, coefficient);
                y_ += mul(y.next() - y_, coefficient);
                z_ += mul(z.next() - z_, coefficient);
                Corners corners;
                corners.set(x_, y_, z_);
                const i32 t[4] = {corners.blend(p), corners.blend(p + 1), corners.blend(p + 2), corners.blend(p + 3)};
                mix = hermite(t, pf);
            }
            // Plaits' Differentiator: the difference, one-pole low-passed.
            lp_ += mul(mix - previous_ - lp_, cutoff);
            previous_ = mix;
            const i32 o = shifted(mul(lp_, gain.next()), e);
            out[i] = o;
            aux[i] = o / (1 << 24) * (1 << 24);  // trunc(32 OUT) / 32
        }
        previous_x_ = x.value;
        previous_y_ = y.value;
        previous_z_ = z.value;
        previous_f0_ = static_cast<u32>(frequency.value);
    }

 private:
    // (0.95 - f0) / (131072 f0) brings Q14 differences to Q29 as
    // (0.95 / f0 - 1) / 4: a Q31 mantissa times 2^exponent.
    struct Gain {
        i32 mantissa;
        u32 exponent;
    };
    static Gain gain_of(u32 f0) {
        const Reciprocal r = reciprocal(f0);  // 1 / f0 = scale 2^(shift + 1) / 2^31
        Gain g;
        g.mantissa = mul(r.scale, 2040109466) - static_cast<i32>(1u << (30 - r.shift));  // 0.95 / f0 - 1
        g.exponent = r.shift - 1;
        return g;
    }

    u32 phase_;
    i32 x_pre_, y_pre_, z_pre_;  // the coordinates smoothed per render, Q28 (0..7)
    i32 x_, y_, z_;              // and per sample
    i32 previous_x_, previous_y_, previous_z_;
    u32 previous_f0_;
    i32 previous_, lp_;          // the differentiator, Q14
    Gain gain_;
    u32 gain_f0_;
    bool settle_;
    bool cached_;                // blended_ holds the wave at coordinates key_
    i32 key_[3];
    i32 blended_[kWaveSize + 3]; // Q14, with Hermite's three neighbours
    Controls controls_;          // per block
};
}  // namespace weave
