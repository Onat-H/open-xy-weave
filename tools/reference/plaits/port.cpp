// Weave's fixed-point engines, driven block by block as engine.cpp drives
// them, before the per-model gains: OUT and AUX in Plaits' units.
#include "engines.h"

#include "harness.h"

namespace {
weave::VirtualAnalogEngine virtual_analog;
weave::WaveshapingEngine waveshaping;

weave::i32 q31(float x) {
    const double v = x * 2147483648.0;
    return v >= 2147483647.0 ? 2147483647 : v <= 0.0 ? 0 : static_cast<weave::i32>(v + 0.5);
}
}

void port_render(int model, unsigned frequency, const float controls[3], int samples, float* out, float* aux) {
    const weave::Controls c = {q31(controls[0]), q31(controls[1]), q31(controls[2])};
    if (model == 0) virtual_analog.init();
    else waveshaping.init();
    weave::i32 o[kChunk], a[kChunk];
    for (int block = 0; block + kBlock <= samples; block += kBlock) {
        if (model == 0) virtual_analog.prepare(c);
        else waveshaping.prepare(c, frequency);
        for (unsigned chunk = 0; chunk < weave::kChunks; ++chunk) {
            if (model == 0) virtual_analog.render(chunk, frequency, o, a, true, true);
            else waveshaping.render(chunk, frequency, o, a, true, true);
            for (int i = 0; i < kChunk; ++i) {
                out[block + chunk * kChunk + i] = o[i] / 536870912.0f;
                aux[block + chunk * kChunk + i] = a[i] / 536870912.0f;
            }
        }
    }
}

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
