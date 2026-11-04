#pragma once
// Plaits' Diffuser (plaits/dsp/fx/diffuser.h) on its FxEngine
// (plaits/dsp/fx/fx_engine.h), in fixed point, for the particle engine.
#include "noise_math.h"

namespace weave {
namespace noise {
// Four all-passes, the fourth swept by a slow LFO, into a loop of a swept
// delay, a low-pass and two more all-passes: Plaits' granular diffuser.
// Its 8,192 words hold 12-bit samples (value 4096 = 1.0, saturating at ±8)
// as FxEngine's FORMAT_12_BIT, truncated toward zero when written; the
// arithmetic between them is Q22. The LFO is stmlib's approximate cosine
// oscillator at Plaits' constant, stepped every 32 samples; its recurrence
// keeps the float coefficient (2 - 22 / 2^24) and is computed exactly but
// for one rounding a step (Q30), where Plaits' float drifts from it by about
// 3e-4 over a second.
class Diffuser {
 public:
    void init() {
        cleared_ = false;  // Reset() clears the lines; here, their first use does
        write_ptr_ = 0;
        lp_decay_ = 0;
        y1_ = 536870560;  // the LFO's initial amplitude, c / 4, Q30
        y0_ = 1 << 29;    // 0.5
    }

    // amount and rt Q31, in_out Q22.
    void process(i32 amount, i32 rt, i32* in_out) {
        const i32 kap = 1342177280;  // 0.625
        const i32 klp = 1610612736;  // 0.75
        if (!cleared_) {
            for (unsigned i = 0; i < kSize; ++i) buffer_[i] = 0;
            cleared_ = true;
        }
        i32 lp = lp_decay_;
        for (unsigned i = 0; i < kChunk; ++i) {
            write_ptr_ = (write_ptr_ - 1) & kMask;
            if ((write_ptr_ & 31) == 0) {  // the LFO steps: Next()
                const i32 y = y0_;
                const i32 slow = static_cast<i32>(wide(y, 22) >> 24);  // (2 - c) y
                y0_ = y * 2 - y1_ - slow;
                y1_ = y;
            }
            const i32 lfo = y1_ + (1 << 29);  // y1 + 0.5, Q30
            const i32 in = in_out[i];
            i32 acc = in;
            i32 r = read(125);  // ap1 TAIL
            acc += mul(r, kap);
            write(0, acc);
            acc = mul(acc, -kap) + r;
            r = read(127 + 179);  // ap2
            acc += mul(r, kap);
            write(127, acc);
            acc = mul(acc, -kap) + r;
            r = read(308 + 268);  // ap3
            acc += mul(r, kap);
            write(308, acc);
            acc = mul(acc, -kap) + r;
            r = interpolate(578, (400 << 16) + mul(lfo, 43 << 17));  // ap4, 400 + 43 lfo
            acc += mul(r, kap);
            write(578, acc);
            acc = mul(acc, -kap) + r;
            r = interpolate(4688, (3070 << 16) + mul(lfo, 340 << 17));  // del, 3070 + 340 lfo
            acc += mul(r, rt);
            lp += mul(acc - lp, klp);
            acc = lp;
            r = read(1023 + 1652);  // dapa
            acc += mul(r, -kap);
            write(1023, acc);
            acc = mul(acc, kap) + r;
            r = read(2677 + 2009);  // dapb
            acc += mul(r, kap);
            write(2677, acc);
            acc = mul(acc, -kap) + r;
            write(4688, acc);  // del
            const i32 wet = acc * 2;
            in_out[i] = in + mul(amount, wet - in);
        }
        lp_decay_ = lp;
    }

 private:
    static const unsigned kSize = 8192, kMask = kSize - 1;

    // Decompress: value / 4096, as Q22.
    i32 read(unsigned offset) const { return buffer_[(write_ptr_ + offset) & kMask] * 1024; }
    // Compress: trunc(value 4096), saturated to 16 bits.
    void write(unsigned offset, i32 value) {
        i32 w = value >= 0 ? value >> 10 : -((-value) >> 10);
        buffer_[(write_ptr_ + offset) & kMask] = static_cast<i16>(clamp(w, -32768, 32767));
    }
    // The line at base, offset Q16 samples, linearly interpolated.
    i32 interpolate(unsigned base, i32 offset) const {
        const unsigned at = write_ptr_ + static_cast<unsigned>(offset >> 16) + base;
        const i32 a = buffer_[at & kMask], b = buffer_[(at + 1) & kMask];
        return a * 1024 + mul((b - a) * 1024, (offset & 0xffff) << 15);
    }

    i16 buffer_[kSize];
    bool cleared_;
    unsigned write_ptr_;
    i32 lp_decay_;
    i32 y0_, y1_;  // the LFO's recurrence, Q30 (±0.5)
};
}  // namespace noise
}  // namespace weave
