// Upstream Plaits engines (float), driven as Weave drives its port: a fixed
// frequency in cycles per sample, constant controls, 16-sample renders.
#include "plaits/dsp/engine/fm_engine.h"
#include "plaits/dsp/engine/grain_engine.h"
#include "plaits/dsp/engine/virtual_analog_engine.h"
#include "plaits/dsp/engine/waveshaping_engine.h"
#include "plaits/dsp/oscillator/oscillator.h"
#include "plaits/dsp/oscillator/variable_saw_oscillator.h"
#include "plaits/dsp/oscillator/variable_shape_oscillator.h"
#include "stmlib/utils/buffer_allocator.h"

#include <cmath>

#include "harness.h"

namespace {
char buffer[16384];
plaits::VirtualAnalogEngine virtual_analog;
plaits::WaveshapingEngine waveshaping;
plaits::FMEngine fm;
plaits::GrainEngine grain;
}

// The note whose NoteToFrequency is this frequency.
static float note_of(double frequency) {
    return static_cast<float>(9.0 + 12.0 * std::log2(frequency / (plaits::a0 * 0.25)));
}

// NoteToFrequency quantizes to 1/256 semitone: the frequency it renders.
double upstream_frequency(double frequency) { return plaits::NoteToFrequency(note_of(frequency)); }

void upstream_render(int model, double frequency, const float controls[3], int samples, float* out, float* aux) {
    stmlib::BufferAllocator allocator(buffer, sizeof(buffer));
    plaits::Engine* const engines[4] = {&virtual_analog, &waveshaping, &fm, &grain};
    plaits::Engine* engine = engines[model];
    engine->Init(&allocator);
    engine->Reset();
    plaits::EngineParameters p;
    p.trigger = plaits::TRIGGER_UNPATCHED;
    p.note = note_of(frequency);
    p.harmonics = controls[0];
    p.timbre = controls[1];
    p.morph = controls[2];
    p.accent = 0.8f;
    bool enveloped = false;
    for (int i = 0; i + kChunk <= samples; i += kChunk) engine->Render(p, out + i, aux + i, kChunk, &enveloped);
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
