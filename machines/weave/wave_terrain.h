#pragma once
// Plaits' WaveTerrainEngine (plaits/dsp/engine2/wave_terrain_engine.cc) and
// the FastSineOscillator (plaits/dsp/oscillator/sine_oscillator.h) that
// draws its path, in fixed point.
#include "engines.h"

namespace weave {
namespace terrain {
// 1 / den for a positive den: den normalised to d in [0.5, 1) by shift, and
// m = 1 / (2 d), Q30, read linearly from a table (relative error below
// 1.6e-5) instead of a division per sample. For num in Q(qn) and den in
// Q(qd), num / den in Q(qr) is mul(num, m) * 2^(shift + qd + qr - qn - 30).
struct Inverse {
    i32 m;
    u32 shift;
};

inline Inverse inverse(u32 den) {
    Inverse r;
    r.shift = static_cast<u32>(clz32(den));
    const u32 d = den << r.shift;  // 2^31..2^32 - 1
    const u32 index = (d >> 24) & 127u;
    const i32 a = kTerrainInverse[index], b = kTerrainInverse[index + 1];
    r.m = a + mul(b - a, static_cast<i32>((d >> 8) & 0xffffu) << 15);
    return r;
}

// num / den in Q32 cycles, wrapping as a phase does: num in Q(qn), den in
// Q(qd), extra = qd + 2 - qn.
inline u32 cycles(i32 num, u32 den, u32 extra) {
    const Inverse r = inverse(den);
    return static_cast<u32>(mul(num, r.m)) << (r.shift + extra);
}

// Plaits' InterpolateIntegratedWave: the slope of an integrated wave at
// sample i + f (Q31), its derivative's linear interpolation, / 1024 in Q29.
inline i32 slope(const i16* wave, u32 i, i32 f) {
    const i32 d0 = wave[i + 1] - wave[i], d1 = wave[i + 2] - wave[i + 1];
    return d0 * (1 << 19) + mul((d1 - d0) * (1 << 19), f);
}

// Plaits' TerrainLookupWT: a bank of 64 integrated waves read as a terrain,
// x across the waves and y along them, differentiated. Q30.
inline i32 waves(i32 x, i32 y, u32 bank) {
    const i32 s = clamp((y >> 1) + kOne29, 0, kOne30);  // (y + 1) 64: sample 0..128, Q23
    const u32 si = static_cast<u32>(s) >> 23;
    const i32 sf = (s & 0x7fffff) << 8;
    // (x + 1) 31.5: wave 0..63, Q24. Upstream reads past the bank's last
    // wave at exactly x = 1 (with weight 0); the port stops short of it.
    const i32 w = clamp(mul((x >> 1) + kOne29, 2113929216), 0, (63 << 24) - 1);
    const i16* const wave = kIntegratedWaves + (bank * 64 + (static_cast<u32>(w) >> 24)) * 132;
    const i32 a = slope(wave, si, sf), b = slope(wave + 132, si, sf);
    return (a + mul(b - a, (w & 0xffffff) << 7)) * 2;
}

// A point of the path, Q30, with xy and (xy)^2 (Q30, Q29) where the
// terrains evaluated there use them, so that neighbours share them.
struct Point {
    i32 x, y, xy, xy2;
};

// Plaits' Terrain(x, y, index), Q30, one function per terrain. Its sines
// carry an offset of 4 cycles to keep their float argument positive; a Q32
// phase wraps instead. Constants are Plaits' float values.
inline i32 height0(const Point& p) {
    // (Squash(Sine(1.273 x), 2) - Sine(0.637 y (x + 1.571))) 0.57
    const i32 a = sine(static_cast<u32>(mul(p.x, 1366873344)) << 3);
    // Squash: 2a / (1 + |2a|); 2a in Q29 is a's Q30 value.
    const Inverse r = inverse(static_cast<u32>(kOne29 + absolute(a)));
    const i32 squashed = mul(a, r.m) * static_cast<i32>(1u << r.shift);
    const i32 b = sine(static_cast<u32>(mul(mul(p.y, (p.x >> 1) + 843424192), 1367947136)) << 4);
    return mul(squashed - b, 1224065664);
}

inline i32 height1(const Point& p) {
    // Sine(Sine(0.637 (x + y)) / (0.2 + (xy)^2) 0.159)
    const i32 s = sine(static_cast<u32>(mul((p.x >> 1) + (p.y >> 1), 1367947136)) << 3);
    return sine(cycles(mul(s, 341449888), static_cast<u32>(107374184 + p.xy2), 1));
}

inline i32 height2(const Point& p) {
    // Sine(Sine(2.387 xy) / (0.35 + (xy)^2) 0.159)
    const i32 s = sine(static_cast<u32>(mul(p.xy, 640755456)) << 5);
    return sine(cycles(mul(s, 341449888), static_cast<u32>(187904816 + p.xy2), 1));
}

inline i32 height3(const Point& p) {
    // Sine(xy / (2 + |5 (x - 0.25) (y + 0.25)|) 6.366)
    const i32 xys = mul((p.x >> 1) - 134217728, (p.y >> 1) + 134217728);  // Q27
    return sine(cycles(mul(p.xy, 1708860160), static_cast<u32>((2 << 27) + 5 * absolute(xys)), 2));
}

inline i32 height4(const Point& p) {
    // Sine(0.159 / (0.17 + |y - 0.25|) + 0.477 / (0.35 + |(x + 0.5) (y + 1.5)|)),
    // as 0.159 (1 / near + 3 / far): Plaits' 0.477 is 3 x 0.159 to 3e-8.
    const Inverse near = inverse(static_cast<u32>(91268056 + absolute((p.y >> 1) - 134217728)));  // Q29
    const Inverse far = inverse(static_cast<u32>(
        93952408 + 2 * absolute(mul((p.x >> 1) + 268435456, (p.y >> 1) + 805306368))));            // Q28
    const i32 sum = (near.m >> (5 - near.shift)) + (far.m >> (6 - far.shift)) * 3;                  // Q27
    return sine(static_cast<u32>(mul(sum, 341449888)) << 5);
}

// Terrains 5 to 7 are the wavetable banks 2, 1 and 0.
inline i32 height(const Point& p, u32 index) {
    switch (index) {
        case 0: return height0(p);
        case 1: return height1(p);
        case 2: return height2(p);
        case 3: return height3(p);
        case 4: return height4(p);
        default: return waves(p.x, p.y, 7 - index);
    }
}

// The same for an index known when compiling, without the switch.
template <unsigned kIndex>
inline i32 height(const Point& p) {
    return kIndex == 0 ? height0(p) : kIndex == 1 ? height1(p) : kIndex == 2 ? height2(p)
         : kIndex == 3 ? height3(p) : kIndex == 4 ? height4(p) : waves(p.x, p.y, 7 - kIndex);
}

// stmlib's fast_rsqrt_carmack of a norm in Q27 (its float bit trick on the
// norm's float encoding, then its one Newton step), Q28. Only for the
// path's rare renormalisation. The norm is at least 2^-5, so y stays below
// 2^31.
inline i32 rsqrt(i32 norm) {
    const u32 n = static_cast<u32>(maximum(norm, 1 << 22));
    const u32 zeros = static_cast<u32>(clz32(n));
    const u32 mantissa = ((n << zeros) << 1) >> 9;  // the 23 bits below the leading one
    const u32 bits = (static_cast<u32>(31 - static_cast<i32>(zeros) - 27 + 127) << 23) | mantissa;
    const u32 guess = 0x5f3759dfu - (bits >> 1);
    // guess = (2^23 + m) 2^(e - 150); in Q28, shifted by e - 122.
    const i32 exponent = static_cast<i32>(guess >> 23) - 122;
    const i64 significand = static_cast<i64>((guess & 0x7fffffu) | 0x800000u);
    const i64 y = exponent >= 0 ? significand << exponent : significand >> -exponent;
    const i32 y31 = static_cast<i32>(y);
    const i64 half = static_cast<i64>(wide(static_cast<u64>(wide(y31, y31) >> 28), n) >> 28);  // norm y^2 / 2, Q28
    const i64 r = wide(y31, static_cast<i32>((3 << 27) - half)) >> 28;                       // y (1.5 - norm y^2 / 2)
    return r > kOne31 ? kOne31 : r < 0 ? 0 : static_cast<i32>(r);
}

// stmlib::ParameterInterpolator over the path's 32 oversampled steps.
struct PathRamp {
    i32 value, step;
    PathRamp(i32 state, i32 target) : value(state), step((target - state) / 32) {}
    i32 next() { return value += step; }
};
}  // namespace terrain

// Plaits' WaveTerrainEngine, "wave terrain": a 2D terrain evaluated along an
// ellipse, 2x oversampled. HARMONICS: the terrain, through five formulas and
// three wavetable banks read as terrains, blended. TIMBRE: the path's
// radius, which narrows at high notes. MORPH: the path's centre along x,
// squeezed against the terrain's left edge at 0, near its right edge at 1.
// OUT: the terrain's height; AUX: a sine phase-modulated by height and path
// together.
class WaveTerrainEngine {
 public:
    static const bool kPorted = true;

    void init() {
        x_ = kOne29;  // FastSineOscillator's x 1, y 0
        y_ = 0;
        epsilon_ = 0;
        amplitude_ = 0;
        offset_ = 0;
        terrain_ = 0;
        timbre_ = 0;
        offset_target_ = 0;
        terrain_target_ = 0;
    }

    void prepare(const Controls& c, u32) {
        timbre_ = c.timbre;
        offset_target_ = mul(c.morph, 2040109440) - kOne30;  // 1.9 morph - 1, Q30
        // min(1.05 harmonics, 1) * 6.9999 (8 terrains, without user data), Q28.
        const i32 extra = mul(c.harmonics, 107374080);  // 0.05 harmonics
        terrain_target_ = mul(c.harmonics > kOne31 - extra ? kOne31 : c.harmonics + extra, 1879021312);
    }

    // AUX reads OUT's heights: only AUX can be skipped.
    void render(unsigned, u32 f0, i32* out, i32* aux, bool, bool want_aux) {
        // Per render, as Plaits: the radius 0.1 + 0.9 timbre a (2 - a), with
        // the attenuation a = max(1 - 8 f0, 0), and the path at f0 / 2.
        const i32 b = f0 >= (1u << 29) ? kOne31 : static_cast<i32>(f0 << 2);  // 1 - a
        const i32 radius = 214748368 + mul(1932735232, mul(timbre_, kOne31 - mul(b, b)));
        // FastSineOscillator: at 0.25 cycle (f0 0.5) and above the path
        // clamps there, silent; below, its amplitude is radius (1 - 4 f0 / 2).
        const bool clamped = f0 >= kHalfCycle;
        const i32 amplitude = clamped ? 0 : mul(radius, kOne31 - static_cast<i32>(f0));
        const i32 epsilon = fast_2_sin(clamped ? kHalfCycle : f0);

        // Plaits renormalises the path when its norm has drifted far.
        const i32 norm = mul(x_, x_) + mul(y_, y_);  // Q27
        if (norm <= (1 << 26) || norm >= (1 << 28)) {
            const i32 scale = terrain::rsqrt(norm);
            x_ = mul(x_, scale) * 8;
            y_ = mul(y_, scale) * 8;
        }

        terrain::PathRamp e(epsilon_, epsilon), a(amplitude_, amplitude);
        Ramp offset(offset_, offset_target_), z(terrain_, terrain_target_);
        // Past a note's first chunk, while no control moves, every ramp
        // holds and the terrains are known for the chunk: a loop for each.
        const u32 held_terrain = static_cast<u32>(terrain_) >> 28;
        if (e.step == 0 && a.step == 0 && offset.step == 0 && z.step == 0 && held_terrain < 7) {
            switch (held_terrain) {
                case 0: run_held<0>(out, aux, want_aux); break;
                case 1: run_held<1>(out, aux, want_aux); break;
                case 2: run_held<2>(out, aux, want_aux); break;
                case 3: run_held<3>(out, aux, want_aux); break;
                case 4: run_held<4>(out, aux, want_aux); break;
                case 5: run_held<5>(out, aux, want_aux); break;
                default: run_held<6>(out, aux, want_aux); break;
            }
            epsilon_ = epsilon;
            amplitude_ = amplitude;
            offset_ = offset_target_;
            terrain_ = terrain_target_;
            return;
        }
        // While the amplitude and the offset hold, as past a note's first
        // chunk, the path's x scale a (1 - |offset|) is one factor, Q31.
        const bool held = a.step == 0 && offset.step == 0;
        const i32 x_scale = mul(amplitude_, kOne30 - absolute(offset_)) * 2;
        for (unsigned i = 0; i < kChunk; ++i) {
            const i32 o = offset.next();
            const i32 g = kOne30 - absolute(o);  // 1 - |offset|, Q30
            const i32 zq = z.next();
            const u32 zi = static_cast<u32>(zq) >> 28;
            const i32 zf = (zq & 0xfffffff) << 3;
            // A fraction of zero needs only the first terrain; xy for
            // terrains 1 to 3, (xy)^2 for 1 and 2.
            const u32 last = zf ? zi + 1 : zi;
            const bool uses_xy = zi <= 3 && last >= 1, uses_xy2 = zi <= 2 && last >= 1;
            i32 height = 0;
            u32 phase = 0;
            for (unsigned j = 0; j < 2; ++j) {
                // The magic circle: x += e y, y -= e x.
                const i32 ej = e.next();
                x_ += mul(ej, y_) * 2;
                y_ -= mul(ej, x_) * 2;
                const i32 aj = a.next();
                terrain::Point p;
                p.y = mul(y_, aj) * 2;  // Q30
                p.x = (held ? mul(x_, x_scale) : mul(mul(x_, aj) * 2, g)) * 2 + o;  // x (1 - |offset|) + offset
                p.xy = uses_xy ? mul(p.x, p.y) * 2 : 0;
                p.xy2 = uses_xy2 ? mul(p.xy, p.xy) : 0;
                const i32 z0 = terrain::height(p, zi);
                // Blended with the next terrain.
                const i32 h = zf ? z0 + mul((terrain::height(p, zi + 1) >> 1) - (z0 >> 1), zf) * 2 : z0;
                height += h >> 2;
                phase += static_cast<u32>(p.y) + static_cast<u32>(h);  // 0.25 (y + z) per step, Q32 cycles
            }
            out[i] = height;  // the steps' mean, Q29
            aux[i] = want_aux ? sine(phase) >> 1 : 0;
        }
        // The ramps end on their targets, as Plaits' float ramps do.
        epsilon_ = epsilon;
        amplitude_ = amplitude;
        offset_ = offset_target_;
        terrain_ = terrain_target_;
    }

 private:
    // Plaits' Fast2Sin(f), epsilon = 2 sin(pi f) as pi f (2 - 0.32 (pi f)^2),
    // for f = f0 / 2 given as f0 (up to 2^31), Q30.
    static i32 fast_2_sin(u32 f0) {
        const i32 fp = static_cast<i32>(wide(f0, 843314880u) >> 31);  // pi f, Q30
        const i32 term = (2 << 29) - mul(mul(fp, fp), 687194752);                    // 2 - 0.32 (pi f)^2, Q29
        return static_cast<i32>(wide(fp, term) >> 29);
    }

    // The loop above with every ramp held on its state and the terrain
    // index kZ: the same steps, the path in registers.
    template <unsigned kZ>
    void run_held(i32* out, i32* aux, bool want_aux) {
        const i32 ej = epsilon_, aj = amplitude_, o = offset_;
        const i32 x_scale = mul(amplitude_, kOne30 - absolute(offset_)) * 2;
        const i32 zf = (terrain_ & 0xfffffff) << 3;
        i32 x = x_, y = y_;
        for (unsigned i = 0; i < kChunk; ++i) {
            i32 height = 0;
            u32 phase = 0;
            for (unsigned j = 0; j < 2; ++j) {
                x += mul(ej, y) * 2;
                y -= mul(ej, x) * 2;
                terrain::Point p;
                p.y = mul(y, aj) * 2;
                p.x = mul(x, x_scale) * 2 + o;
                // xy for terrains 1 to 3, (xy)^2 for 1 and 2; unread elsewhere.
                p.xy = kZ <= 3 ? mul(p.x, p.y) * 2 : 0;
                p.xy2 = kZ <= 2 ? mul(p.xy, p.xy) : 0;
                const i32 z0 = terrain::height<kZ>(p);
                const i32 h = zf ? z0 + mul((terrain::height<kZ + 1>(p) >> 1) - (z0 >> 1), zf) * 2 : z0;
                height += h >> 2;
                phase += static_cast<u32>(p.y) + static_cast<u32>(h);
            }
            out[i] = height;
            aux[i] = want_aux ? sine(phase) >> 1 : 0;
        }
        x_ = x;
        y_ = y;
    }

    i32 x_, y_;                  // the path's state, Q29
    i32 epsilon_, amplitude_;    // Q30, Q31
    i32 offset_, terrain_;       // Q30, Q28 (0..7)
    // Per block.
    i32 timbre_, offset_target_, terrain_target_;
};
}  // namespace weave
