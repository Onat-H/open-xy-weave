#pragma once
#include <opxy/hardware/AudioFormat.hpp>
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

// The engines with long delay lines, kept apart from the others: the SDK clears
// a voice's whole storage at every note start, which at their size would cost
// every note, in every model, several percent of a block.
union LargeEngines {
    ParticleEngine particle;
    StringEngine string;
    StringMachineEngine string_machine;
};
inline bool large_model(u32 model) { return model == kParticle || model == kString || model == kStringMachine; }

// Every model's engine; only the selected one runs. The voice, the display
// and the comparison with upstream all drive it through these calls. The
// three 6-op models share one engine, each with its own patch bank.
struct Engines {
    LargeEngines* large;  // the caller's, for the models large_model() names
    union {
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
        ModalEngine modal;
        BassDrumEngine bass_drum;
        SnareDrumEngine snare_drum;
        HiHatEngine hi_hat;
        VirtualAnalogVcfEngine va_vcf;
        PhaseDistortionEngine phase_distortion;
        SixOpEngine six_op;
        WaveTerrainEngine wave_terrain;
        ChiptuneEngine chiptune;
    };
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

// The engines' calls, defined once in core.cpp (machine.json's sources):
// the voice and the screen both run engines, and the SDK links no function
// that two objects define.
// settle: the voice's and the screen's engines start with their smoothed
// controls at the controls' first values; the comparison with upstream
// starts them from 0, as upstream's fresh engines do.
void engine_init(Engines& e, u32 model, bool settle = true);
// Once per block; f0 is the block's first pitch.
void engine_prepare(Engines& e, u32 model, const Controls& c, u32 f0);
// One 16-sample chunk of OUT and AUX, Q29.
void engine_render(Engines& e, u32 model, unsigned chunk, u32 f0, i32* out, i32* aux, bool want_out, bool want_aux);

// What the voices play, for the screen. Each voice stores the loudest sample
// of its block, per model so that the track on screen rarely reads another's,
// and counts the block; the screen takes the peak each frame. In the browser
// preview, audio and screen are separate instances and the count stands still.
struct Meter {
    volatile u32 beat;
    volatile i32 peak[kModels];  // Q31
};
extern Meter meter;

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

// Models whose sound follows the note alone, with no times or rates counted
// in samples (or that scale theirs by Controls' rate_shift): at Eco they
// render at half the rate, 22.05 kHz.
inline bool halves(u32 model) {
    switch (model) {
        case kVirtualAnalog: case kWaveshaping: case kFm: case kGrain: case kAdditive: case kWavetable: case kChord:
        case kVirtualAnalogVcf: case kPhaseDistortion: case kSixOpA: case kSixOpB: case kSixOpC: case kWaveTerrain:
        case kStringMachine: case kChiptune: case kSwarm: case kString: case kModal:
            return true;
        default:
            return false;
    }
}

// One Plaits voice: the selected model's engine and its two post-processing
// limiters. Changing model restarts the engine, not the note.
struct Voice {
    u32 model;
    bool fresh;  // the note's first block, its trigger's rising edge
    bool eco;    // this note renders at half the rate
    Limiter limiter[2];
    i32 history[2][5];  // OUT's and AUX's last five half-rate samples, for the interpolation
    Engines engine;
};
// As many as the SDK keeps voices: definition.json's voiceCapacity plus one.
const unsigned kLargeEngines = 9;
// State shared by every voice of a track: chiptune's arpeggio, which steps
// from note to note, and the random draws of its random mode; and the large
// engines, one lent to each voice whose model uses one.
struct Shared {
    bool primed;  // storage starts zeroed
    chip::Arpeggiator arpeggiator;
    Random random;
    u32 lent;     // a bit per large engine
    LargeEngines large[kLargeEngines];
};
}
