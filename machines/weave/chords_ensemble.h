#pragma once
// stmlib's NaiveSvf (stmlib/dsp/filter.h) and Plaits' Ensemble
// (plaits/dsp/fx/ensemble.h on its FxEngine, plaits/dsp/fx/fx_engine.h), as
// the string machine engine uses them, in fixed point.
#include "chords_bank.h"

namespace weave {
namespace chords {
// stmlib's NaiveSvf at resonance 1 (damping 1), low-pass, with its
// frequency set FREQUENCY_DIRTY: 2 pi f, f held at 0.158.
struct Svf {
    i32 f;       // 2 pi f, Q31
    i32 lp, bp;  // Q29

    void init() {
        f = 0;
        lp = bp = 0;
    }
    // cutoff Q32, at most kSvfLimit.
    void set(u32 cutoff) { f = static_cast<i32>(wide(cutoff, 3373259426u) >> 30); }  // pi cutoff, Q31
    i32 process(i32 in) {
        lp += mul(f, bp);
        bp += mul(f, in - bp - lp);  // the high-pass: in less the damped band-pass and the low-pass
        return lp;
    }
};
const u32 kSvfLimit = 678604864;  // 0.158f, Q32

// Plaits' Ensemble: each channel and a chorus of three taps, two from its
// own delay line and one from the other's, swept by a slow (0.75 Hz) and a
// fast (6.57 Hz) LFO three ways 120 degrees apart. The two 511-sample lines
// share one 1024-word buffer as in Plaits' FxEngine; here its samples are 16
// bits (Plaits: float), Q14, which halves the buffer to 2 KB.
class Ensemble {
 public:
    void init() {
        phase_1_ = phase_2_ = 0;
        write_ = 0;
        for (unsigned k = 0; k < kSize; ++k) line_[k] = 0;
    }

    // amount and depth Q31; left and right Q29, in place. A channel not
    // wanted keeps its dry signal; both lines are written regardless. At half
    // the rate (shift 1) the LFOs step twice as far and the delays count half
    // as many samples.
    void process(i32 amount, i32 depth, u32 shift, i32* left, i32* right, bool want_left, bool want_right) {
        const i32 dry = kOne31 - (amount >> 1);
        const i32 wet_gain = mul(kTwoTaps, amount);  // each tap's 0.33 times amount, and 2 for Q28
        const i32 a = mul(depth, 1342177280) >> shift, b = mul(depth, 134217728) >> shift;  // 160 depth and 16 depth, / 256
        const i32 centre = (192 << 22) >> shift;
        const u32 slow = 67289u << shift, fast = 589980u << shift;  // 0.75 Hz, 6.57 Hz
        const bool wet = amount != 0;
        for (unsigned i = 0; i < kChunk; ++i) {
            write_ = (write_ - 1) & (kSize - 1);
            phase_1_ += slow;
            phase_2_ += fast;
            line_[write_] = store(left[i]);
            line_[(write_ + kRight) & (kSize - 1)] = store(right[i]);
            if (!wet) continue;
            // Plaits' SineRaw: lut_sine without interpolation. Delays in
            // samples, Q22: 192 + 160 depth slow + 16 depth fast.
            const i32 mod_1 = mul(kSine[phase_1_ >> 23], a) + mul(kSine[phase_2_ >> 23], b) + centre;
            const i32 mod_2 = mul(kSine[(phase_1_ + kOneThird) >> 23], a) + mul(kSine[(phase_2_ + kOneThird) >> 23], b) + centre;
            const i32 mod_3 = mul(kSine[(phase_1_ + kTwoThirds) >> 23], a) + mul(kSine[(phase_2_ + kTwoThirds) >> 23], b) + centre;
            if (want_left) {
                const i32 chorus = tap(0, mod_1) + tap(0, mod_2) + tap(kRight, mod_3);  // Q28
                left[i] = mul(chorus, wet_gain) + mul(left[i], dry);
            }
            if (want_right) {
                const i32 chorus = tap(kRight, mod_1) + tap(kRight, mod_2) + tap(0, mod_3);
                right[i] = mul(chorus, wet_gain) + mul(right[i], dry);
            }
        }
    }

 private:
    static const unsigned kSize = 1024;
    static const unsigned kRight = 512;           // the second line's base
    static const u32 kOneThird = 1417339207u;
    static const u32 kTwoThirds = 2834678415u;
    static const i32 kTwoTaps = 1417339264;       // 2 x 0.33f, Q31

    // Q29 to the line's Q14, rounded and saturated.
    static i16 store(i32 x) { return static_cast<i16>(clamp(((x >> 14) + 1) >> 1, -32767, 32767)); }
    // A line read delay samples back (Q22), linearly interpolated, Q28.
    i32 tap(unsigned base, i32 delay) const {
        const unsigned index = write_ + base + static_cast<unsigned>(delay >> 22);
        const i32 x = line_[index & (kSize - 1)], y = line_[(index + 1) & (kSize - 1)];
        return x * 16384 + mul((y - x) * 16384, (delay & ((1 << 22) - 1)) << 9);
    }

    u32 phase_1_, phase_2_;
    unsigned write_;
    i16 line_[kSize];
};
}  // namespace chords
}  // namespace weave
