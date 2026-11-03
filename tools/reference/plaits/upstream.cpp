// Upstream Plaits engines (float), driven as Weave drives its port: a fixed
// frequency in cycles per sample, constant controls, 16-sample renders, and
// TRIG patched with a note: rising on the first render, high after it.
#include "plaits/dsp/engine/additive_engine.h"
#include "plaits/dsp/engine/bass_drum_engine.h"
#include "plaits/dsp/engine/chord_engine.h"
#include "plaits/dsp/engine/fm_engine.h"
#include "plaits/dsp/engine/grain_engine.h"
#include "plaits/dsp/engine/hi_hat_engine.h"
#include "plaits/dsp/engine/modal_engine.h"
#include "plaits/dsp/engine/noise_engine.h"
#include "plaits/dsp/engine/particle_engine.h"
#include "plaits/dsp/engine/snare_drum_engine.h"
#include "plaits/dsp/engine/speech_engine.h"
#include "plaits/dsp/engine/string_engine.h"
#include "plaits/dsp/engine/swarm_engine.h"
#include "plaits/dsp/engine/virtual_analog_engine.h"
#include "plaits/dsp/engine/waveshaping_engine.h"
#include "plaits/dsp/engine/wavetable_engine.h"
#include "plaits/dsp/engine2/chiptune_engine.h"
#include "plaits/dsp/engine2/phase_distortion_engine.h"
#include "plaits/dsp/engine2/six_op_engine.h"
#include "plaits/dsp/engine2/string_machine_engine.h"
#include "plaits/dsp/engine2/virtual_analog_vcf_engine.h"
#include "plaits/dsp/engine2/wave_terrain_engine.h"
#include "plaits/dsp/oscillator/oscillator.h"
#include "plaits/dsp/oscillator/variable_saw_oscillator.h"
#include "plaits/dsp/oscillator/variable_shape_oscillator.h"
#include "plaits/resources.h"
#include "stmlib/utils/buffer_allocator.h"
#include "stmlib/utils/random.h"

#include <cmath>

#include "harness.h"

namespace {
char buffer[16384];  // Plaits' shared engine buffer (plaits.cc)
plaits::VirtualAnalogEngine virtual_analog;
plaits::WaveshapingEngine waveshaping;
plaits::FMEngine fm;
plaits::GrainEngine grain;
plaits::AdditiveEngine additive;
plaits::WavetableEngine wavetable;
plaits::ChordEngine chord;
plaits::SpeechEngine speech;
plaits::SwarmEngine swarm;
plaits::NoiseEngine noise;
plaits::ParticleEngine particle;
plaits::StringEngine string;
plaits::ModalEngine modal;
plaits::BassDrumEngine bass_drum;
plaits::SnareDrumEngine snare_drum;
plaits::HiHatEngine hi_hat;
plaits::VirtualAnalogVCFEngine va_vcf;
plaits::PhaseDistortionEngine phase_distortion;
plaits::SixOpEngine six_op;
plaits::WaveTerrainEngine wave_terrain;
plaits::StringMachineEngine string_machine;
plaits::ChiptuneEngine chiptune;
// Models as harness.h numbers them; 18 to 20 are one engine with three banks.
plaits::Engine* const engines[kModels] = {
    &virtual_analog, &waveshaping, &fm, &grain, &additive, &wavetable, &chord, &speech,
    &swarm, &noise, &particle, &string, &modal, &bass_drum, &snare_drum, &hi_hat,
    &va_vcf, &phase_distortion, &six_op, &six_op, &six_op, &wave_terrain, &string_machine, &chiptune};
}

// The note whose NoteToFrequency is this frequency.
static float note_of(double frequency) {
    return static_cast<float>(9.0 + 12.0 * std::log2(frequency / (plaits::a0 * 0.25)));
}

// NoteToFrequency quantizes to 1/256 semitone: the frequency it renders.
double upstream_frequency(double frequency) { return plaits::NoteToFrequency(note_of(frequency)); }

void upstream_render(int model, double frequency, const float controls[3], int samples, float* out, float* aux) {
    stmlib::BufferAllocator allocator(buffer, sizeof(buffer));
    plaits::Engine* engine = engines[model];
    stmlib::Random::Seed(0x21);  // stmlib's own seed, as each port engine starts
    engine->Init(&allocator);
    // Voice::Render without user data: the 6-op models load their factory banks.
    engine->LoadUserData(model >= 18 && model <= 20 ? plaits::fm_patches_table[model - 18] : nullptr);
    engine->Reset();
    plaits::EngineParameters p;
    p.note = note_of(frequency);
    p.harmonics = controls[0];
    p.timbre = controls[1];
    p.morph = controls[2];
    p.accent = 0.8f;
    bool enveloped = false;
    for (int i = 0; i + kChunk <= samples; i += kChunk) {
        p.trigger = i == 0 ? plaits::TRIGGER_RISING_EDGE | plaits::TRIGGER_HIGH : plaits::TRIGGER_HIGH;
        // Voice::Render, with TRIG patched, TIMBRE not and its attenuverter
        // at 0, hands chiptune its TIMBRE amount as envelope shape each block.
        if (model == 23) chiptune.set_envelope_shape(0.0f);
        if (model == 7) {
            // As Voice::Render sets them with TRIG patched and the FM and
            // MORPH CV unpatched: the FM and MORPH attenuverters, at 0.
            speech.set_prosody_amount(0.0f);
            speech.set_speed(0.0f);
        }
        engine->Render(p, out + i, aux + i, kChunk, &enveloped);
    }
}

void upstream_oscillator(int kind, double master, double frequency, float pw, float waveshape, int samples, float* out) {
    static plaits::VariableShapeOscillator shape;
    static plaits::VariableSawOscillator saw;
    static plaits::Oscillator slope;
    shape.Init();
    saw.Init();
    slope.Init();
    for (int i = 0; i + kChunk <= samples; i += kChunk) {
        if (kind == 0) shape.Render(float(master), float(frequency), pw, waveshape, out + i, kChunk);
        else if (kind == 1) saw.Render(float(frequency), pw, waveshape, out + i, kChunk);
        else slope.Render<plaits::OSCILLATOR_SHAPE_SLOPE>(float(frequency), pw, out + i, kChunk);
    }
}
