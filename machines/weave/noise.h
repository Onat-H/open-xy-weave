#pragma once
// Plaits' NoiseEngine (plaits/dsp/engine/noise_engine.cc) with its
// ClockedNoise (plaits/dsp/noise/clocked_noise.h), in fixed point.
#include "engines.h"
#include "noise_filter.h"

namespace weave {
namespace noise {
// Plaits' ClockedNoise: white noise held by a sample and hold at a clock
// frequency, its steps band-limited, crossfading to the raw noise from a
// quarter of the sample rate up. One random word a sample, whatever the
// clock. Frequencies Q31 (1.0 = the sample rate, its upper limit), the
// output Q30. Plaits' GetFloat rounds the word to 24 bits; this noise uses
// all 32, a difference far below the filters' own rounding.
class ClockedNoise {
 public:
    void init() {
        phase_ = 0;
        sample_ = 0;
        next_sample_ = 0;
        frequency_ = 2147484;  // 0.001
        edge_.init();
    }

    void render(bool sync, u32 frequency, Random& random, i32* out) {
        if (frequency > static_cast<u32>(kOne31)) frequency = kOne31;
        edge_.prepare(frequency_, frequency);
        Glide fm(static_cast<i32>(frequency_), static_cast<i32>(frequency));
        i32 next_sample = next_sample_, sample = sample_;
        if (sync) phase_ = 1u << 31;  // 1.0: the first sample steps
        for (unsigned i = 0; i < kChunk; ++i) {
            i32 this_sample = next_sample;
            next_sample = 0;
            const u32 f = static_cast<u32>(fm.next());
            const i32 raw = static_cast<i32>(random.word() - 0x80000000u) >> 1;  // 2 u - 1, Q30
            const i32 raw_amount = f <= (1u << 29) ? 0 : f >= (1u << 30) ? kOne31 : static_cast<i32>(f - (1u << 29)) * 4;
            phase_ += f;
            if (phase_ >= (1u << 31)) {
                phase_ -= 1u << 31;
                const i32 t = edge_.at(phase_, f);
                const i32 discontinuity = raw - sample;
                this_sample += mul(discontinuity, this_blep(t));
                next_sample += mul(discontinuity, next_blep(t));
                sample = raw;
            }
            next_sample += sample;
            out[i] = this_sample + mul(raw_amount, raw - this_sample);
        }
        frequency_ = frequency;
        next_sample_ = next_sample;
        sample_ = sample;
    }

    // A chunk nobody hears: the clock moves and the chunk's draws are taken,
    // one step of the generator for all 16, so that what shares it is
    // unchanged. The held sample stays until the next edge after one is heard.
    void skip(bool sync, u32 frequency, Random& random) {
        if (frequency > static_cast<u32>(kOne31)) frequency = kOne31;
        const Glide fm(static_cast<i32>(frequency_), static_cast<i32>(frequency));
        // The ramp's 15 steps from frequency_ and its last, on the target.
        const u32 sum = frequency_ * (kChunk - 1) + static_cast<u32>(fm.step) * ((kChunk - 1) * kChunk / 2) + frequency;
        if (sync) phase_ = 0;  // 1.0 and 0 step alike, within Q31
        phase_ = (phase_ + sum) & 0x7fffffffu;
        random.state = random.state * 2001863745u + 2210837584u;
        frequency_ = frequency;
        next_sample_ = sample_;
    }

 private:
    u32 phase_;  // Q31, 0..1 (1.0 at a sync)
    i32 sample_, next_sample_;
    u32 frequency_;
    EdgeClock edge_;
};

// The noise engine's coefficients for one sample: both filters' and the
// input gain 1 / sqrt((0.5 + q) 40 f0).
struct NoiseCoefficients {
    i32 g0, g1;  // tan(pi f0), tan(pi f1), Q28
    u32 r;       // 1 / q, Q25
    i32 gain;    // Q24, held below 128
};

inline NoiseCoefficients noise_coefficients(u32 f0, u32 f1, u32 q21) {
    NoiseCoefficients c;
    c.g0 = tan_accurate(f0);
    c.g1 = tan_accurate(f1);
    const Reciprocal rq = inverse(q21);
    c.r = static_cast<u32>(rq.scale) >> (16 - rq.shift);  // 2^46 / q21
    const Float x = times(times(make(q21 + (1u << 20), -21), make(f0, -32)), make(40, 0));
    c.gain = signed_of(rsqrt(x), 24);
    return c;
}
}  // namespace noise

// Plaits' NoiseEngine, "filtered noise". Two sample and holds clock white
// noise at a rate TIMBRE sets (the second HARMONICS' interval away) into
// state variable filters at the note and HARMONICS away from it, their
// resonance MORPH. OUT: the first through one filter morphing from
// low-pass through band-pass to high-pass (HARMONICS). AUX: both through
// band-passes, a pair of resonant peaks. Each input is scaled by
// 1 / sqrt((0.5 + q) 40 f0), as Plaits keeps the level. OUT and AUX hold
// within ±4, Q29's range, which Plaits passes at the lowest notes (up to 8 at
// 27.5 Hz); engine.cpp's limiter takes them from there.
class NoiseEngine {
 public:
    static const bool kPorted = true;

    void init() {
        random_.init();
        clocked_noise_[0].init();
        clocked_noise_[1].init();
        lp_hp_filter_.init();
        bp_filter_.init();
        f0_ = f1_ = 0;
        q_ = 0;
        mode_ = 0;
        current_.g0 = current_.g1 = 0;
        current_.r = 0;
        current_.gain = 0;
        held_.init();
    }

    void prepare(const Controls& c, u32 f0) {
        sync_ = (c.trigger & kTriggerRisingEdge) != 0;
        if (held_.same(c, f0)) return;
        // HARMONICS: f1 is 48 h - 24 semitones from the note, 4 h - 2 octaves.
        interval_ = mul(c.harmonics, 4 << 24) - (2 << 24);  // Q24 octaves
        // The clock: note 152 timbre - 24 (TRIG patched), A4 at note 69.
        const i32 clock_octaves = mul(c.timbre, 212511403) - 130023424;  // (152 t - 93) / 12, Q24
        clock_f_ = noise::transpose(kA4, clock_octaves, 0xffffffffu) >> 1;  // Q31
        // The second clock: clock_f f1 / f0, with f1 held at NoteToFrequency's top.
        i32 octaves = interval_;
        const u32 f = noise::note_range(f0);
        if (noise::transpose(f, interval_, 0x80000000u) > noise::kNoteMaximum) {
            const i32 headroom = mul((136 * 65536 - midi_note(f)) * 64, 715827883);  // semitones to octaves, Q24
            if (headroom < octaves) octaves = headroom;
        }
        clock_1_ = noise::transpose(kA4, clock_octaves + octaves, 0xffffffffu) >> 1;
        // q = 0.5 2^(10 morph), Q21.
        q_target_ = noise::fixed_of(noise::exp2(mul(c.morph, 10 << 24)), 20);
        mode_target_ = c.harmonics;
    }

    void render(unsigned chunk, u32 f0, i32* out, i32* aux, bool want_out, bool want_aux) {
        const bool sync = sync_ && chunk == 0;
        i32 noise[2][kChunk];
        clocked_noise_[0].render(sync, clock_f_, random_, noise[0]);
        if (want_aux) {
            clocked_noise_[1].render(sync, clock_1_, random_, noise[1]);
        } else {
            clocked_noise_[1].skip(sync, clock_1_, random_);
        }
        if (!want_out && !want_aux) {
            for (unsigned i = 0; i < kChunk; ++i) out[i] = aux[i] = 0;
            return;
        }
        f0 = noise::note_range(f0);
        const u32 f1 = noise::note_range(noise::transpose(f0, interval_, 0x80000000u));
        // Plaits sets its filters each sample from cutoffs and a resonance it
        // interpolates over the render. In the note's first chunk, where they
        // rise from Plaits' zero state, the port does too; in a later chunk
        // that moves, it interpolates the coefficients toward the chunk's end
        // instead (exactly only if a cutoff crosses a quarter of the sample rate).
        const bool moving = f0 != f0_ || f1 != f1_ || q_target_ != q_;
        if (!moving && mode_ == mode_target_ && !want_aux) {
            run_held(noise[0], out, aux);
            return;
        }
        bool exact = moving && q_ == 0;
        noise::NoiseCoefficients target = current_;
        noise::SvfCoefficients to_0 = lp_hp_filter_, to_1 = bp_filter_;
        if (moving && !exact) {
            target = noise::noise_coefficients(f0, f1, q_target_);
            to_0 = noise::svf_coefficients(target.g0, target.r);
            to_1 = noise::svf_coefficients(target.g1, target.r);
            exact = to_0.shift != lp_hp_filter_.shift || to_1.shift != bp_filter_.shift;
        }
        noise::Glide f0_ramp(static_cast<i32>(f0_), static_cast<i32>(f0)), f1_ramp(static_cast<i32>(f1_), static_cast<i32>(f1));
        noise::Glide q_ramp(static_cast<i32>(q_), static_cast<i32>(q_target_)), mode(mode_, mode_target_);
        noise::Glide gain(current_.gain, target.gain), g_0(lp_hp_filter_.g, to_0.g), g_1(bp_filter_.g, to_1.g);
        noise::Glide G_0(lp_hp_filter_.G, to_0.G), K_0(lp_hp_filter_.K, to_0.K), r_0(lp_hp_filter_.r, to_0.r);
        noise::Glide G_1(bp_filter_.G, to_1.G), K_1(bp_filter_.K, to_1.K);
        const bool sliding = moving && !exact;
        for (unsigned i = 0; i < kChunk; ++i) {
            if (exact) {
                current_ = noise::noise_coefficients(static_cast<u32>(f0_ramp.next()), static_cast<u32>(f1_ramp.next()),
                                                     static_cast<u32>(q_ramp.next()));
                set(current_);
            } else if (sliding) {
                current_.gain = gain.next();
                lp_hp_filter_.g = g_0.next();
                lp_hp_filter_.G = G_0.next();
                lp_hp_filter_.K = K_0.next();
                lp_hp_filter_.r = r_0.next();
                bp_filter_.g = g_1.next();
                bp_filter_.G = G_1.next();
                bp_filter_.K = K_1.next();
            }
            const i32 m = mode.next();
            // Q22 inputs: the noise (Q30) times the gain (Q24).
            const i32 in_1 = clamp(mul(noise[0][i], current_.gain) >> 1, -noise::Svf::kLimit, noise::Svf::kLimit);
            i32 lp;
            // Plaits' lp_hp_filter_ and bp_filter_[0] are one filter: same
            // input, coefficients and start, so OUT and AUX share it.
            const i32 bp = lp_hp_filter_.process(in_1, lp);
            if (want_out) {
                // ProcessMultimodeLPtoHP's gains, Q31; out over 4 in Q22.
                const i32 hp_gain = m > kOne30 ? (kOne30 - m) * 2 : 0;    // min(1 - 2 mode, 0)
                const i32 lp_gain = m < kOne30 ? kOne31 - m * 2 : 0;      // max(1 - 2 mode, 0)
                const i32 bp_gain = m < kOne30 ? m * 2 : (kOne31 - m) * 2;  // 1 - 2 |mode - 0.5|
                const i32 hp = lp_hp_filter_.high_pass_quarter(in_1, bp, lp);
                const i32 o = mul(hp_gain, hp) + (mul(bp_gain, bp) >> 2) + (mul(lp_gain, lp) >> 2);
                out[i] = clamp(o, -(1 << 22), (1 << 22) - 1) * 512;  // Q20 to Q29, within ±4
            } else {
                out[i] = 0;
            }
            if (want_aux) {
                const i32 in_2 = clamp(mul(noise[1][i], current_.gain) >> 1, -noise::Svf::kLimit, noise::Svf::kLimit);
                const i32 bp_2 = bp_filter_.process(in_2, lp);
                aux[i] = clamp(bp + bp_2, -(1 << 24), (1 << 24) - 1) * 128;  // Q22 to Q29, within ±4
            } else {
                aux[i] = 0;
            }
        }
        if (sliding) current_ = target;
        f0_ = f0;
        f1_ = f1;
        q_ = q_target_;
        mode_ = mode_target_;
    }

 private:
    void set(const noise::NoiseCoefficients& c) {
        lp_hp_filter_.set(c.g0, c.r);
        bp_filter_.set(c.g1, c.r);
    }

    Random random_;
    // The loop above while the filter and the mode rest and only OUT is heard.
    void run_held(const i32* noise, i32* out, i32* aux) {
        const i32 m = mode_, level = current_.gain;
        const i32 hp_gain = m > kOne30 ? (kOne30 - m) * 2 : 0;
        const i32 lp_gain = m < kOne30 ? kOne31 - m * 2 : 0;
        const i32 bp_gain = m < kOne30 ? m * 2 : (kOne31 - m) * 2;
        for (unsigned i = 0; i < kChunk; ++i) {
            const i32 in = clamp(mul(noise[i], level) >> 1, -noise::Svf::kLimit, noise::Svf::kLimit);
            i32 lp;
            const i32 bp = lp_hp_filter_.process(in, lp);
            const i32 hp = lp_hp_filter_.high_pass_quarter(in, bp, lp);
            const i32 o = mul(hp_gain, hp) + (mul(bp_gain, bp) >> 2) + (mul(lp_gain, lp) >> 2);
            out[i] = clamp(o, -(1 << 22), (1 << 22) - 1) * 512;
            aux[i] = 0;
        }
    }

    noise::ClockedNoise clocked_noise_[2];
    noise::Svf lp_hp_filter_, bp_filter_;  // bp_filter_[1]; bp_filter_[0] is lp_hp_filter_
    u32 f0_, f1_, q_;                      // the last chunk's cutoffs, Q32, and q, Q21
    i32 mode_;
    noise::NoiseCoefficients current_;
    // Per block.
    i32 interval_;  // f1 / f0, Q24 octaves
    u32 clock_f_, clock_1_;
    HeldControls held_;
    u32 q_target_;
    i32 mode_target_;
    bool sync_;
};
}  // namespace weave
