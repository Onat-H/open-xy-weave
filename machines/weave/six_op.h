#pragma once
// Plaits' SixOpEngine (plaits/dsp/engine2/six_op_engine.cc) and its DX7
// voice (plaits/dsp/fm/voice.h), "6-operator FM synth", in fixed point; one
// engine plays each of the three factory banks (models 6op 1 to 6op 3).
#include "engines.h"
#include "six_op_envelope.h"
#include "six_op_lfo.h"
#include "six_op_operator.h"

namespace weave {
// A DX7 voice of six sine operators in one of 32 algorithms, with its
// operator and pitch envelopes, LFO, keyboard and velocity scaling, playing
// one of the bank's 32 patches. HARMONICS: the patch, chosen at the note's
// trigger. TIMBRE: brightness, every modulator's level up or down (up to 2
// levels, 12 dB, either way, within the level's headroom). MORPH: the
// envelopes' speed, from 16 times faster attacks and decays (0) through the
// patch's own (0.5) to 16 times slower (1). AUX: the same signal as OUT. The
// engine makes its own envelope, from TRIG: the gate is held while the voice
// sounds, so the patch's release (its own speed at MORPH 0.3) never runs and
// the OP-XY's envelope ends the note.
//
// Plaits keeps two such voices, so a release overlaps the next note, and
// renders one of them per call for two calls' worth of samples (staggered),
// so the load stays even. A Weave voice plays a single note, its engine
// restarted at each start: the second Plaits voice never receives a patch,
// and chunks 1 and 3 each render 32 samples of the first, whose second half
// chunks 2 and 0 play. A new patch's first render is silent, Plaits' blank
// while its voice sets the patch up: the note sounds from its 48th sample.
class SixOpEngine {
 public:
    static const bool kPorted = true;

    void init(u32 bank) {
        shift_ = 0;
        bank_ = bank;
        patch_ = kNoPatch;
        setting_up_ = false;
        gate_ = false;
        rising_ = high_ = false;
        note_ = 48 << 16;        // fm::Voice::Init's note and normalized velocity
        velocity_ = 10 << 21;
        index_ = 0;
        accent_ = kAccent;
        note_frequency_ = kA4;
        brightness_ = 0;
        ad_ = release_ = six_op::pow2_linear(0);
        held_patch_ = kNoPatch;
        for (unsigned i = 0; i < six_op::kOperators; ++i) {
            operators_[i].phase = 0;
            operators_[i].amplitude = 0;
            envelopes_[i].init();
        }
        pitch_envelope_.init();
        feedback_[0] = feedback_[1] = 0;
        lfo_.init();
        for (unsigned i = 0; i < kChunk; ++i) pending_[i] = 0;
    }

    void prepare(const Controls& c, u32 f0) {
        index_ = patch_index(c.harmonics);
        rising_ = c.trigger & kTriggerRisingEdge;
        high_ = c.trigger & kTriggerHigh;
        accent_ = c.accent;
        note_frequency_ = f0;
        brightness_ = (c.timbre - kOne30) >> 5;  // (timbre - 0.5) * 32 TL, Q21
        // Pow2Fast<1>((0.5 - morph) * 8) and Pow2Fast<1>(-|morph - 0.3| * 8).
        ad_ = six_op::pow2_linear((kOne30 - c.morph) >> 4);
        release_ = six_op::pow2_linear(-(absolute(c.morph - 644245120) >> 4));
        shift_ = c.rate_shift;
    }

    void render(unsigned chunk, u32 f0, i32* out, i32* aux, bool, bool) {
        if (chunk == 0 && rising_) {
            // The trigger loads the patch HARMONICS selects (LoadPatch:
            // unless already loaded) and restarts the LFO.
            const u32 patch = bank_ * 32 + index_;
            if (patch != patch_) {
                patch_ = patch;
                setting_up_ = true;
            }
            lfo_.reset(patch_);
        }
        if (patch_ == kNoPatch) {
            for (unsigned i = 0; i < kChunk; ++i) out[i] = aux[i] = 0;
            return;
        }
        // At half the rate a chunk lasts twice as long: the LFO steps twice,
        // and chunk 0 renders where chunk 1 does at the full rate.
        lfo_.step(patch_);
        if (shift_) lfo_.step(patch_);
        if (shift_ ? chunk != 0 : !(chunk & 1)) {
            for (unsigned i = 0; i < kChunk; ++i) out[i] = aux[i] = pending_[i];
            return;
        }
        i32 voice[six_op::kSize];
        render_voice(f0, voice);
        for (unsigned i = 0; i < kChunk; ++i) {
            out[i] = aux[i] = voice[i];
            pending_[i] = voice[kChunk + i];
        }
    }

 private:
    static const u32 kNoPatch = 0xffffffffu;

    // stmlib's HysteresisQuantizer2(32, 0.005) on harmonics * 1.02, from its
    // initial state: Plaits reads it only at the trigger, its first call
    // after the engine starts.
    static u32 patch_index(i32 harmonics) {
        const i64 v = static_cast<i64>(wide(static_cast<u32>(harmonics), 2190433280u) >> 26);  // harmonics * 1.02f * 32, Q31
        if (v <= (1 << 30)) return 0;                                       // at most 0.5: 0
        const i64 q = (v - 10737418) >> 31;                                 // v - 0.5 + 0.495
        return q > 31 ? 31 : static_cast<u32>(q);
    }

    // fm::Voice::Render over 32 samples: the envelopes step once, at the
    // render's rate, then the operators run with the algorithm. Q29.
    void render_voice(u32 f0, i32* out) {
        using namespace six_op;
        if (setting_up_) {
            setting_up_ = false;
            for (unsigned i = 0; i < kSize; ++i) out[i] = 0;
            return;
        }
        const u32 patch = patch_, word = kSixOpPatch[patch], algorithm = word & 31u;
        const bool gate = high_;
        // A render's rate is its 32 samples (64 at half the rate), times each
        // operator's rate scaling.
        const i32 samples = 5 + static_cast<i32>(shift_);
        const Scale attack = {ad_.mantissa, ad_.exponent + samples}, release = {release_.mantissa, release_.exponent + samples};
        const i32 pitch = pitch_envelope_.render(gate, kSixOpPitchLevel + patch * 4, kSixOpPitchRate + patch * 4,
                                                 attack, release);
        const u32 f = exp2_times(f0, pitch + lfo_.pitch_mod(patch));

        // The note and velocity scale the levels from the note's start on.
        const bool note_on = gate && !gate_;
        gate_ = gate;
        if (note_on) {
            velocity_ = normalized_velocity(accent_);
            note_ = note_of(note_frequency_ >> shift_);  // the note, at either rate
            if (word & (1u << 8))
                for (unsigned i = 0; i < kOperators; ++i) operators_[i].phase = 0;
        }

        const i32 amp_mod = lfo_.amp_mod(patch);
        // What the operators take from the note and MORPH holds with them.
        const bool held = patch == held_patch_ && note_ == held_note_ && velocity_ == held_velocity_ && brightness_ == held_brightness_ &&
                          ad_.mantissa == held_ad_.mantissa && ad_.exponent == held_ad_.exponent &&
                          release_.mantissa == held_rel_.mantissa && release_.exponent == held_rel_.exponent;
        if (!held) {
            held_patch_ = patch;
            held_note_ = note_;
            held_velocity_ = velocity_;
            held_brightness_ = brightness_;
            held_ad_ = ad_;
            held_rel_ = release_;
        }
        // 1 - 2^(6.4 (0 - 1)) as 2^(-6.4), for an operator without amp mod sensitivity.
        const Scale none = pow2_quadratic(mul(-kOne30, 214748368));
        const i32 still = none.exponent + 2 > 0 ? none.mantissa << (none.exponent + 2) : none.mantissa >> -(none.exponent + 2);
        u32 frequency[kOperators];
        i32 amplitude[kOperators];
        for (unsigned i = 0; i < kOperators; ++i) {
            const u32 q = patch * kOperators + i, bits = kSixOpOperator[q], ratio = kSixOpRatio[q];
            // The patch's ratio of the note (pitch modulated), or a fixed frequency; below Nyquist.
            if (bits & (1u << 6)) {
                frequency[i] = ratio << shift_;  // a fixed frequency in Hz: twice the cycles at half the rate
            } else {
                const u64 scaled = wide(f, ratio) >> (bits & 63u);
                frequency[i] = scaled > kHalfCycle ? kHalfCycle : static_cast<u32>(scaled);
            }
            if (!held) {
                const Scale scaling = rate_scaling(note_, (bits >> 7) & 7u);
                held_attack_[i] = product(scaling, attack);
                held_release_[i] = product(scaling, release);
                // Keyboard scaling, velocity and brightness, up to the level's headroom to 99.
                const u32 depths = kSixOpScaling[q];
                const i32 keyboard = keyboard_scaling(note_, depths & 0xffu, (depths >> 8) & 0xffu, (depths >> 16) & 0xffu,
                                                      (bits >> 22) & 3u, (bits >> 24) & 3u);
                const i32 bonus = keyboard + velocity_ * static_cast<i32>((bits >> 12) & 7u) +
                                  (is_modulator(algorithm, i) ? brightness_ : 0);
                held_bonus_[i] = minimum(bonus, static_cast<i32>((bits >> 15) & 127u) << 21);
            }
            i32 levels[4];
            for (unsigned k = 0; k < 4; ++k) levels[k] = static_cast<i32>(kSixOpLevel[q * 4 + k]) << 20;
            const i32 level = envelopes_[i].render(gate, levels, kSixOpRate + q * 4, held_attack_[i], held_release_[i]) + held_bonus_[i];
            // Plaits' exponential amplitude modulation (Dexed's): the level
            // times 1 - 2^(6.4 (sensitivity amp_mod - 1)); without sensitivity, one value for all.
            const i32 sensitivity = kSixOpAmpModSensitivity[(bits >> 10) & 3u];
            i32 down = still;
            if (sensitivity) {
                const i32 depth = mul(sensitivity, amp_mod) * 2 - kOne30;  // Q30
                const Scale m = pow2_quadratic(mul(depth, 214748368));     // 6.4 depth, Q24
                down = m.exponent + 2 > 0 ? m.mantissa << (m.exponent + 2) : m.mantissa >> -(m.exponent + 2);
            }
            amplitude[i] = six_op::amplitude(pow2_quadratic(mul(level, kOne31 - down) - (14 << 24)));
        }

        i32 buffers[3][kSize];
        for (unsigned i = 0; i < kSize; ++i) buffers[0][i] = 0;
        render_algorithm(algorithm, operators_, frequency, amplitude, feedback_, (word >> 5) & 7u, buffers);
        for (unsigned i = 0; i < kSize; ++i) out[i] = soft_clip(buffers[0][i]);  // SoftClip(sum * 0.25)
    }

    u32 bank_;
    u32 patch_;        // bank * 32 + index, or none before the first trigger
    bool setting_up_;  // the patch is new: its first render is silent
    bool gate_;        // the voice's gate at its last render
    bool rising_, high_;
    i32 note_;         // the note at its start, Q16
    i32 velocity_;     // normalized velocity at its start, TL units, Q21
    six_op::Operator operators_[six_op::kOperators];
    six_op::Envelope<true> envelopes_[six_op::kOperators];
    six_op::Envelope<false> pitch_envelope_;
    i32 feedback_[2];  // the feedback operator's last two outputs, Q26
    six_op::Lfo lfo_;
    i32 pending_[kChunk];  // the render's second half, for the next chunk, Q29
    // Per block.
    u32 index_, note_frequency_;
    i32 accent_, brightness_;
    six_op::Scale ad_, release_;
    // What the operators hold for the note, the patch, the accent and MORPH.
    six_op::Scale held_attack_[six_op::kOperators], held_release_[six_op::kOperators];
    i32 held_bonus_[six_op::kOperators];
    six_op::Scale held_ad_, held_rel_;
    u32 held_patch_;
    i32 held_note_, held_velocity_, held_brightness_;
    u32 shift_;  // Controls' rate_shift
};
}  // namespace weave
