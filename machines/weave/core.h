#pragma once
#include <opxy/audio.hpp>
#include "engines.h"
#include "fm.h"
#include "grain.h"
#include "additive.h"
#include "wavetable.h"
#include "chord.h"
#include "speech.h"
#include "swarm.h"
#include "noise.h"
#include "particle.h"
#include "string_model.h"
#include "modal.h"
#include "bass_drum.h"
#include "snare_drum.h"
#include "hi_hat.h"
#include "va_vcf.h"
#include "phase_distortion.h"
#include "six_op.h"
#include "wave_terrain.h"
#include "string_machine.h"
#include "chiptune.h"

namespace weave {
// Plaits 1.2's models in the Model control's order: its green bank, its red
// bank, then the orange bank 1.2 added (Plaits itself lists that one first).
enum Model {
    kVirtualAnalog, kWaveshaping, kFm, kGrain, kAdditive, kWavetable, kChord, kSpeech,
    kSwarm, kNoise, kParticle, kString, kModal, kBassDrum, kSnareDrum, kHiHat,
    kVirtualAnalogVcf, kPhaseDistortion, kSixOpA, kSixOpB, kSixOpC, kWaveTerrain, kStringMachine, kChiptune,
    kModels
};

// The Model control's choice, as definition.json's enum quantizes it.
inline u32 model_from(i32 q31) {
    const u32 model = (static_cast<u32>(unipolar(q31)) >> 16) * kModels >> 15;
    return model < kModels ? model : kModels - 1;
}

// Every model's engine; only the selected one runs. The voice, the display
// and the comparison with upstream all drive it through these calls. The
// three 6-op models share one engine, each with its own patch bank.
union Engines {
    VirtualAnalogEngine virtual_analog;
    WaveshapingEngine waveshaping;
    FmEngine fm;
    GrainEngine grain;
    AdditiveEngine additive;
    WavetableEngine wavetable;
    ChordEngine chord;
    SpeechEngine speech;
    SwarmEngine swarm;
    NoiseEngine noise;
    ParticleEngine particle;
    StringEngine string;
    ModalEngine modal;
    BassDrumEngine bass_drum;
    SnareDrumEngine snare_drum;
    HiHatEngine hi_hat;
    VirtualAnalogVcfEngine va_vcf;
    PhaseDistortionEngine phase_distortion;
    SixOpEngine six_op;
    WaveTerrainEngine wave_terrain;
    StringMachineEngine string_machine;
    ChiptuneEngine chiptune;
};

// Whether a model's engine is ported; the others are silent placeholders.
inline bool ported(u32 model) {
    switch (model) {
        case kChord: return ChordEngine::kPorted;
        case kSpeech: return SpeechEngine::kPorted;
        case kSwarm: return SwarmEngine::kPorted;
        case kNoise: return NoiseEngine::kPorted;
        case kParticle: return ParticleEngine::kPorted;
        case kString: return StringEngine::kPorted;
        case kModal: return ModalEngine::kPorted;
        case kBassDrum: return BassDrumEngine::kPorted;
        case kSnareDrum: return SnareDrumEngine::kPorted;
        case kHiHat: return HiHatEngine::kPorted;
        case kVirtualAnalogVcf: return VirtualAnalogVcfEngine::kPorted;
        case kPhaseDistortion: return PhaseDistortionEngine::kPorted;
        case kSixOpA: case kSixOpB: case kSixOpC: return SixOpEngine::kPorted;
        case kWaveTerrain: return WaveTerrainEngine::kPorted;
        case kStringMachine: return StringMachineEngine::kPorted;
        case kChiptune: return ChiptuneEngine::kPorted;
        default: return true;
    }
}

// settle: the voice's and the screen's engines start with their smoothed
// controls at the controls' first values; the comparison with upstream
// starts them from 0, as upstream's fresh engines do.
inline void engine_init(Engines& e, u32 model, bool settle = true) {
    switch (model) {
        case kVirtualAnalog: e.virtual_analog.init(); break;
        case kWaveshaping: e.waveshaping.init(); break;
        case kFm: e.fm.init(); break;
        case kGrain: e.grain.init(); break;
        case kAdditive: e.additive.init(); break;
        case kWavetable: e.wavetable.init(settle); break;
        case kChord: e.chord.init(settle); break;
        case kSpeech: e.speech.init(); break;
        case kSwarm: e.swarm.init(); break;
        case kNoise: e.noise.init(); break;
        case kParticle: e.particle.init(); break;
        case kString: e.string.init(); break;
        case kModal: e.modal.init(settle); break;
        case kBassDrum: e.bass_drum.init(); break;
        case kSnareDrum: e.snare_drum.init(); break;
        case kHiHat: e.hi_hat.init(); break;
        case kVirtualAnalogVcf: e.va_vcf.init(); break;
        case kPhaseDistortion: e.phase_distortion.init(); break;
        case kSixOpA: case kSixOpB: case kSixOpC: e.six_op.init(model - kSixOpA); break;
        case kWaveTerrain: e.wave_terrain.init(); break;
        case kStringMachine: e.string_machine.init(settle); break;
        default: e.chiptune.init(); break;
    }
}

// Once per block; f0 is the block's first pitch.
inline void engine_prepare(Engines& e, u32 model, const Controls& c, u32 f0) {
    switch (model) {
        case kVirtualAnalog: e.virtual_analog.prepare(c); break;
        case kWaveshaping: e.waveshaping.prepare(c, f0); break;
        case kFm: e.fm.prepare(c, f0); break;
        case kGrain: e.grain.prepare(c, f0); break;
        case kAdditive: e.additive.prepare(c, f0); break;
        case kWavetable: e.wavetable.prepare(c, f0); break;
        case kChord: e.chord.prepare(c, f0); break;
        case kSpeech: e.speech.prepare(c, f0); break;
        case kSwarm: e.swarm.prepare(c, f0); break;
        case kNoise: e.noise.prepare(c, f0); break;
        case kParticle: e.particle.prepare(c, f0); break;
        case kString: e.string.prepare(c, f0); break;
        case kModal: e.modal.prepare(c, f0); break;
        case kBassDrum: e.bass_drum.prepare(c, f0); break;
        case kSnareDrum: e.snare_drum.prepare(c, f0); break;
        case kHiHat: e.hi_hat.prepare(c, f0); break;
        case kVirtualAnalogVcf: e.va_vcf.prepare(c, f0); break;
        case kPhaseDistortion: e.phase_distortion.prepare(c, f0); break;
        case kSixOpA: case kSixOpB: case kSixOpC: e.six_op.prepare(c, f0); break;
        case kWaveTerrain: e.wave_terrain.prepare(c, f0); break;
        case kStringMachine: e.string_machine.prepare(c, f0); break;
        default: e.chiptune.prepare(c, f0); break;
    }
}

// One 16-sample chunk of OUT and AUX, Q29.
inline void engine_render(Engines& e, u32 model, unsigned chunk, u32 f0, i32* out, i32* aux,
                          bool want_out, bool want_aux) {
    switch (model) {
        case kVirtualAnalog: e.virtual_analog.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kWaveshaping: e.waveshaping.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kFm: e.fm.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kGrain: e.grain.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kAdditive: e.additive.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kWavetable: e.wavetable.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kChord: e.chord.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kSpeech: e.speech.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kSwarm: e.swarm.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kNoise: e.noise.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kParticle: e.particle.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kString: e.string.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kModal: e.modal.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kBassDrum: e.bass_drum.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kSnareDrum: e.snare_drum.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kHiHat: e.hi_hat.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kVirtualAnalogVcf: e.va_vcf.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kPhaseDistortion: e.phase_distortion.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kSixOpA: case kSixOpB: case kSixOpC: e.six_op.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kWaveTerrain: e.wave_terrain.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kStringMachine: e.string_machine.render(chunk, f0, out, aux, want_out, want_aux); break;
        default: e.chiptune.render(chunk, f0, out, aux, want_out, want_aux); break;
    }
}

// stmlib's Limiter, for the models whose Plaits gain is negative: the signal
// times the pre-gain, its peak followed (attack 0.05, release 0.00002 a
// sample) and divided out above 1, then times 0.8. The division is a Newton
// step a sample on the reciprocal, which the slow peak keeps converged.
struct Limiter {
    i32 peak;     // Q27
    i32 inverse;  // 1 / peak while above 1, Q30

    void init() {
        peak = 1 << 26;  // 0.5
        inverse = kOne30;
    }
    // in Q29, pre_gain Q29 (positive); Q29.
    i32 process(i32 in, i32 pre_gain) {
        const i32 s = mul(in, pre_gain);  // Q27
        const i32 error = absolute(s) - peak;
        peak += mul(error, error > 0 ? 107374182 : 42950);  // 0.05, 0.00002
        if (peak <= (1 << 27)) {
            inverse = kOne30;
        } else {
            const i32 product = mul(peak, inverse);                    // peak / peak' ~ 1, Q26
            inverse = mul(inverse, (2 << 26) - product) * 32;          // r (2 - peak r), Q30
        }
        // s gain 0.8, Q26, within Q29's +-4 while the peak catches up.
        return clamp(mul(mul(s, inverse), 1717986918), -(1 << 28), (1 << 28) - 1) * 8;
    }
};

// One Plaits voice: the selected model's engine and its two post-processing
// limiters. Changing model restarts the engine, not the note.
struct Voice {
    u32 model;
    bool fresh;  // the note's first block, its trigger's rising edge
    Limiter limiter[2];
    Engines engine;
};
// State shared by every voice of a track: chiptune's arpeggio, which steps
// from note to note, and the random draws of its random mode.
struct Shared {
    bool primed;  // storage starts zeroed
    chip::Arpeggiator arpeggiator;
    Random random;
};
}
