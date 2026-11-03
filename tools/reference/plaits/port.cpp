// Weave's fixed-point engines, driven block by block as engine.cpp drives
// them, before the per-model gains: OUT and AUX in Plaits' units.
#include "core.h"

#include "harness.h"

namespace {
weave::Engines engine;

weave::i32 q31(float x) {
    const double v = x * 2147483648.0;
    return v >= 2147483647.0 ? 2147483647 : v <= 0.0 ? 0 : static_cast<weave::i32>(v + 0.5);
}
}

void port_render(int model, unsigned frequency, const float controls[3], int samples, float* out, float* aux) {
    weave::Controls c = {q31(controls[0]), q31(controls[1]), q31(controls[2]), 0, weave::kAccent};
    const weave::u32 m = static_cast<weave::u32>(model);
    weave::engine_init(engine, m, false);  // from 0, as upstream's fresh engines
    weave::i32 o[kChunk], a[kChunk];
    for (int block = 0; block + kBlock <= samples; block += kBlock) {
        c.trigger = block == 0 ? weave::kTriggerRisingEdge | weave::kTriggerHigh : weave::kTriggerHigh;
        weave::engine_prepare(engine, m, c, frequency);
        for (unsigned chunk = 0; chunk < weave::kChunks; ++chunk) {
            weave::engine_render(engine, m, chunk, frequency, o, a, true, true);
            for (int i = 0; i < kChunk; ++i) {
                out[block + chunk * kChunk + i] = o[i] / 536870912.0f;
                aux[block + chunk * kChunk + i] = a[i] / 536870912.0f;
            }
        }
    }
}

bool port_ported(int model) { return weave::ported(static_cast<weave::u32>(model)); }

void port_oscillator(int kind, unsigned master, unsigned frequency, float pw, float waveshape, int samples, float* out) {
    static weave::VariableShapeOscillator shape;
    static weave::VariableSawOscillator saw;
    static weave::SlopeOscillator slope;
    shape.init();
    saw.init();
    slope.init();
    const unsigned width = pw >= 1.0f ? 0xffffffffu : static_cast<unsigned>(pw * 4294967296.0);
    weave::i32 o[kChunk];
    for (int i = 0; i + kChunk <= samples; i += kChunk) {
        if (kind == 0) shape.render(master, frequency, width, q31(waveshape), o);
        else if (kind == 1) saw.render(frequency, width, q31(waveshape), o);
        else slope.render(frequency, width, o);
        for (int k = 0; k < kChunk; ++k) out[i + k] = o[k] / 536870912.0f;
    }
}
