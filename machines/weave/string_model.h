#pragma once
// Plaits' StringEngine (plaits/dsp/engine/string_engine.cc) with its
// StringVoice and String (plaits/dsp/physical_modelling/string_voice.cc,
// string.cc), in fixed point.
#include "physical_dsp.h"

namespace weave {
// Plaits' StringEngine, "inharmonic string modelling": a Karplus-Strong
// string struck by a burst of low-passed noise one period long. HARMONICS:
// the string's non-linearity; below a quarter a curved bridge (the pitch
// bends with the amplitude), above it dispersion (an allpass stretches the
// partials; from 0.82 a noisy delay as well). TIMBRE: brightness, of the
// burst and of the damping filter in the loop. MORPH: damping; from about
// 0.94 it crossfades to infinite decay. AUX: the burst alone. Accent (0.8)
// brightens and lengthens both, as in Plaits.
//
// Plaits rings three strings in turn, one per trigger. A Weave note restarts
// the engine and triggers once, so only Plaits' first string ever sounds:
// the port keeps that one. The second string, silent at its initial 0.01
// cycles, still draws a noise sample per sample in dispersion mode, so the
// generator steps past those 16 draws a chunk and the noise matches Plaits'.
//
// The string's samples are Q26, its delay lines physical::DelayLine: int16,
// with the newest 128 (and 32 of the allpass's 256) samples also in int32,
// read whenever the string is that short (above about 350 Hz). The int16
// copy's rounding lets a low string's tail follow Plaits' to about -70 dB;
// once the string and its input stay below -69 dB for 4,096 samples it is
// silent (Weave triggers once a note) and costs nothing more.
class StringEngine {
 public:
    static const bool kPorted = true;

    void init() {
        random_.init();
        excitation_.set(physical::tan_of(42949673, physical::tan_dirty_ratio(42949673)), 21474836);  // 0.01, Q 100
        excitation_.reset();
        remaining_noise_ = 0;
        exciting_ = false;
        string_.reset();
        stretch_.reset();
        damping_.set(0, 0);
        damping_.reset();
        dc_x_ = dc_y_ = 0;
        delay_ = 100 << 21;  // String::Init; Reset leaves it
        dispersion_noise_ = 0;
        curved_bridge_ = 0;
        src_phase_ = 0;
        out_sample_[0] = out_sample_[1] = 0;
        quiet_ = 0;
        silent_ = false;
        trigger_ = 0;
        dispersion_ = false;
        brightness_ = damping_amount_ = 0;
        held_damping_ = -1;  // none yet: MORPH is never negative
        shift_ = 0;
        held_.init();
        stretch_point_ = stretch_slope_ = noise_amount_ = bridge_curving_ = ap_gain_ = 0;
    }

    void prepare(const Controls& c, u32) {
        trigger_ = c.trigger;
        shift_ = c.rate_shift;
        if (held_.same(c, 0)) return;
        // StringVoice: TIMBRE squared is the brightness; accent brightens and damps less.
        const i32 timbre = mul(c.timbre, c.timbre);
        const i32 accent = c.accent >> 2;  // 0.25 accent
        brightness_ = timbre + mul(accent, kOne31 - timbre);
        damping_amount_ = c.morph + mul(accent, kOne31 - c.morph);
        // HARMONICS: (h - 0.24) * 4.166 below 0.24, (h - 0.26) * 1.35135 above 0.26.
        const i32 h = c.harmonics;
        i32 amount = h < 515396076 ? mul(515396076 - h, 1118302110) * 8 : h > 558345748 ? mul(h - 558345748, 1451001014) * 2 : 0;
        dispersion_ = h > 558345748;
        amount = minimum(amount, kOne31);
        // Per String::ProcessInternal, for the amount's either sign.
        stretch_point_ = mul(amount + mul(amount, kOne31 - amount), 483183821);  // amount (2 - amount) 0.225
        stretch_slope_ = 876173328 - mul(stretch_point_, 661424964);            // 0.408 - 0.308 stretch_point
        const i32 noise = amount > 1610612736 ? (amount - 1610612736) * 4 : 0;   // 4 (amount - 0.75)
        noise_amount_ = mul(mul(noise, noise), 214748365);                       // its square, 0.1
        bridge_curving_ = mul(mul(amount, amount), 21474836);                   // amount^2 0.01
        ap_gain_ = -mul(1327144894, physical::fraction(static_cast<u32>(amount), 322122547u + static_cast<u32>(amount)));
    }

    // OUT rings from the burst AUX holds: both are always computed.
    void render(unsigned chunk, u32 f0, i32* out, i32* aux, bool, bool) {
        const bool trigger = chunk == 0 && (trigger_ & kTriggerRisingEdge);
        if (trigger) {
            silent_ = false;
            quiet_ = 0;
        }
        if (silent_) {
            for (unsigned i = 0; i < kChunk; ++i) out[i] = aux[i] = 0;
            return;
        }
        i32 temp[kChunk];
        excite(trigger, f0, temp);
        i32 peak = 0;
        for (unsigned i = 0; i < kChunk; ++i) {
            aux[i] = temp[i] * 8;
            peak = maximum(peak, absolute(temp[i]));
        }
        peak = maximum(peak, process(f0, temp, out));
        // Plaits' second string, in dispersion mode: 16 draws, as one step.
        if (dispersion_) random_.state = random_.state * 2001863745u + 2210837584u;
        quiet_ = remaining_noise_ == 0 && peak < kQuiet ? quiet_ + kChunk : 0;
        silent_ = quiet_ >= kQuietSamples;
    }

 private:
    static const i32 kQuiet = 3 << 13;            // three int16 steps, Q26: -69 dB
    static const u32 kQuietSamples = 4096;

    // StringVoice::Render's excitation: on a trigger, a burst of white noise
    // 1 / f0 samples long, through a low-pass (Q 0.5) two octaves above the
    // note, moved by brightness over six octaves. Q26.
    void excite(bool trigger, u32 f0, i32* temp) {
        if (trigger) {
            const i32 b = brightness_;
            const i32 bend = b + mul(b, kOne31 - b) - kOne30;                       // b (2 - b) - 0.5
            const u32 cutoff = physical::cutoff(f0, transposition(mul(bend, 72 << 16) + (24 << 16)), 2143188736u);  // 4 f0, below 0.499
            excitation_.set(physical::tan_of(cutoff, physical::tan_dirty_ratio(cutoff)), static_cast<physical::u64>(1) << 32);
            if (f0 == 0) f0 = 1;
            u32 length = 0xffffffffu / f0;  // size_t(1 / f0): a rare division, at the trigger
            if (length != 0xffffffffu && static_cast<u32>((length + 1) * f0) == 0) ++length;
            remaining_noise_ = length;
        }
        if (!exciting_ && !trigger) {
            for (unsigned i = 0; i < kChunk; ++i) temp[i] = 0;
            return;
        }
        const unsigned noise = remaining_noise_ < kChunk ? remaining_noise_ : kChunk;
        remaining_noise_ -= noise;
        for (unsigned i = 0; i < kChunk; ++i) {
            i32 x = i < noise ? static_cast<i32>(random_.word() - kHalfCycle) >> 5 : 0;  // 2 GetFloat() - 1
            // White noise at half the rate packs its power below half the
            // band: the filter would pass twice as much of it.
            if (shift_) x = mul(x, 1518500250);  // 1 / sqrt(2)
            temp[i] = excitation_.low_pass(x);
        }
        // Once the burst has rung out (below -120 dB), the filter rests.
        exciting_ = remaining_noise_ != 0 || absolute(excitation_.s1) >= 64 || absolute(excitation_.s2) >= 64;
        if (!exciting_) excitation_.reset();
    }

    // String::Process: a delay of 1 / f0 (shortened by the damping filter's
    // own delay) through a DC blocker and the damping low-pass, read with
    // the bridge's curving or through the dispersion allpass. Below 43 Hz,
    // where 1 / f0 exceeds the line, the string runs slower and is
    // upsampled linearly, as in Plaits. Q26 in, Q29 out; returns the
    // largest sample the string took.
    i32 process(u32 f0, const i32* in, i32* out) {
        // The delay, the damping filter and its delay hold with the note,
        // MORPH and TIMBRE.
        const i32 d = damping_amount_;
        if (f0 != held_f0_ || d != held_damping_ || brightness_ != held_brightness_) {
            held_f0_ = f0;
            held_damping_ = d;
            held_brightness_ = brightness_;
            const u32 period = physical::period(f0);
            delay_held_ = clampu(period, 4u << 21, 1020u << 21);
            src_ratio_ = static_cast<u32>(wide(delay_held_, f0) >> 23);  // delay f0

            // The damping filter's cutoff, in semitones above the note.
            i32 b = brightness_;
            i32 cutoff = (12 << 16) + mul(mul(d, d), 60 << 16) + mul(b, 24 << 16);  // Q16
            cutoff = minimum(cutoff, 84 << 16);
            u32 damping_f = physical::cutoff(f0, transposition(cutoff), 2143188736u);   // below 0.499
            if (d >= 2040109440) {  // 0.95: crossfade to infinite decay
                const i32 t = d - 2040109440 >= 107374182 ? kOne31 : (d - 2040109440) * 20;
                b += mul(t, kOne31 - b);
                damping_f += static_cast<u32>(mul(t, static_cast<i32>((2147054208u - damping_f) >> 1))) << 1;  // toward 0.4999
                cutoff += mul(t, (128 << 16) - cutoff);
            }
            damping_.set(physical::tan_of(damping_f, physical::tan_fast_ratio(damping_f)), static_cast<physical::u64>(1) << 32);
            // Interpolate(lut_svf_shift, cutoff, 1): the filter's delay, compensated.
            const u32 index = static_cast<u32>(cutoff) >> 16;
            const i32 low = kStringSvfShift[index], high = kStringSvfShift[index + 1];
            compensation_ = low + mul(high - low, (cutoff & 0xffff) << 15);
            bright_ = b;
        }
        const u32 delay = delay_held_;
        const i32 compensation = compensation_, b = bright_;
        // Linear upsampling, Q30 phases: only while the period overflows the line.
        u32 src_ratio = src_ratio_;
        if (src_ratio >= 1073634432u) {  // 0.9999
            src_phase_ = kOne30;
            src_ratio = kOne30;
        }
        const i32 target = mul(static_cast<i32>(delay), compensation);  // Q21
        const i32 step = (target - delay_) / static_cast<i32>(kChunk);  // ParameterInterpolator

        // (160 / 44100) delay within 1..2.1, folded into the main delay's
        // share of the allpass: (0.408 - 0.308 stretch) correction. The delay
        // counted at the full rate: the note's period in time.
        const i32 correction = delay >> (31 - shift_) ? 1127428915
            : clamp(mul(static_cast<i32>(delay << shift_), 7791324) * 256, kOne29, 1127428915);  // Q29
        const i32 main_share = mul(stretch_slope_, correction) * 4;
        const i32 noise_filter = 128849019 + mul(mul(b, b), 2018634629);  // 0.06 + 0.94 b^2

        const i32 dc_pole = shift_ ? 2145536186 : 2146509696;
        i32 value = delay_;
        unsigned steps = 0;
        i32 peak = 0;
        for (unsigned i = 0; i < kChunk; ++i) {
            src_phase_ += src_ratio;
            if (src_phase_ > static_cast<u32>(kOne30)) {
                src_phase_ -= kOne30;
                value += step;
                ++steps;
                i32 s;
                if (dispersion_) {
                    const i32 noise = static_cast<i32>(random_.word() - kHalfCycle) >> 1;  // GetFloat() - 0.5
                    dispersion_noise_ += mul(noise_filter, noise - dispersion_noise_);
                    const u32 length = static_cast<u32>(value) + static_cast<u32>(mul(value, mul(dispersion_noise_, noise_amount_)));
                    const i32 ap_delay = mul(static_cast<i32>(length >> 1), stretch_point_) * 2;
                    const u32 main_delay = length - static_cast<u32>(mul(ap_delay, main_share));
                    if (ap_delay >= (4 << 21) && main_delay >= (4u << 21)) {
                        s = stretch_.allpass(string_.read(main_delay), static_cast<u32>(ap_delay) >> 21, ap_gain_);
                    } else {
                        s = string_.read_hermite(length);
                    }
                } else {
                    // The bridge curves with the last sample's amplitude.
                    const i32 bend = mul(curved_bridge_, bridge_curving_) * 64;  // Q31
                    s = string_.read_hermite(static_cast<u32>(value) - static_cast<u32>(mul(value, bend)));
                    const i32 excess = absolute(s) - 1677722;  // |s| - 0.025, Q26
                    curved_bridge_ = excess <= 0 ? 0 : s > 0 ? excess : -(excess + (excess >> 1));  // 2 excess (1 or -1.5), Q25
                }
                s = clamp(s + *in, -1342177280, 1342177280);  // +-20
                // stmlib's DCBlocker, 20 Hz at either rate: its pole takes
                // its share of the string's decay on every pass.
                const i32 x = s;
                dc_y_ = mul(dc_y_, dc_pole) + x - dc_x_;
                dc_x_ = x;
                s = damping_.low_pass(dc_y_);
                string_.write(s);
                peak = maximum(peak, absolute(s));
                out_sample_[1] = out_sample_[0];
                out_sample_[0] = s;
            }
            // Crossfade(out_sample_[1], out_sample_[0], src_phase_).
            const i32 o = src_ratio == static_cast<u32>(kOne30) ? out_sample_[0]
                : out_sample_[1] + mul(out_sample_[0] - out_sample_[1], src_phase_ >= static_cast<u32>(kOne30) ? kOne31 : static_cast<i32>(src_phase_ << 1));
            *out++ = clamp(o, -(1 << 28), (1 << 28) - 1) * 8;
            ++in;
        }
        // The interpolator's state: its target once all 16 steps were taken.
        delay_ = steps == kChunk ? target : value;
        return peak;
    }

    Random random_;
    // StringVoice.
    physical::Svf excitation_;
    u32 remaining_noise_;
    bool exciting_;
    // String.
    physical::DelayLine<128, 1024> string_;
    physical::DelayLine<32, 256> stretch_;
    physical::Svf damping_;
    i32 dc_x_, dc_y_;               // Q26
    i32 delay_;                     // the interpolated delay, Q21
    i32 dispersion_noise_;          // Q31
    i32 curved_bridge_;             // Q25
    u32 src_phase_;                 // Q30
    i32 out_sample_[2];             // Q26
    u32 quiet_;                     // samples the string has been quiet
    bool silent_;
    // Per block.
    u32 trigger_;
    bool dispersion_;
    i32 brightness_, damping_amount_;
    // What holds with the note, MORPH and TIMBRE.
    u32 held_f0_, delay_held_, src_ratio_;
    i32 held_damping_, held_brightness_, compensation_, bright_;
    u32 shift_;  // Controls' rate_shift
    HeldControls held_;
    i32 stretch_point_, stretch_slope_, noise_amount_, bridge_curving_, ap_gain_;
};
}  // namespace weave
