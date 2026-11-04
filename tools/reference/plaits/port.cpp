// Weave's fixed-point engines, driven block by block as engine.cpp drives
// them, before the per-model gains: OUT and AUX in Plaits' units.
#include "core.h"

#include "harness.h"

namespace {
weave::Engines engine;
weave::LargeEngines large;

weave::i32 q31(float x) {
    const double v = x * 2147483648.0;
    return v >= 2147483647.0 ? 2147483647 : v <= 0.0 ? 0 : static_cast<weave::i32>(v + 0.5);
}
}

bool port_together = false;

namespace {
// out or aux null: that output is not stored.
void render_outputs(int model, unsigned frequency, const float controls[3], int samples, float* out, float* aux,
                    bool want_out, bool want_aux) {
    weave::Controls c = {q31(controls[0]), q31(controls[1]), q31(controls[2]), 0, weave::kAccent};
    const weave::u32 m = static_cast<weave::u32>(model);
    engine.large = &large;
    weave::engine_init(engine, m, false);  // from 0, as upstream's fresh engines
    weave::i32 o[kChunk], a[kChunk];
    for (int block = 0; block + kBlock <= samples; block += kBlock) {
        c.trigger = block == 0 ? weave::kTriggerRisingEdge | weave::kTriggerHigh : weave::kTriggerHigh;
        weave::engine_prepare(engine, m, c, frequency);
        for (unsigned chunk = 0; chunk < weave::kChunks; ++chunk) {
            weave::engine_render(engine, m, chunk, frequency, o, a, want_out, want_aux);
            for (int i = 0; i < kChunk; ++i) {
                if (out) out[block + chunk * kChunk + i] = o[i] / 536870912.0f;
                if (aux) aux[block + chunk * kChunk + i] = a[i] / 536870912.0f;
            }
        }
    }
}
}

// Each output alone, as a voice renders it with Aux at 0 or 100; or, with
// compare's "together", both at once, as Aux between them does.
void port_render(int model, unsigned frequency, const float controls[3], int samples, float* out, float* aux) {
    if (port_together) {
        render_outputs(model, frequency, controls, samples, out, aux, true, true);
    } else {
        render_outputs(model, frequency, controls, samples, out, nullptr, true, false);
        // Chord's AUX skips the voices off the root, and this comparison's start
        // from 0 rotates the voices through the chord, leaving each at another
        // phase. A voice's start is settled, where AUX alone is exact (sound.cpp).
        const bool with_out = model == weave::kChord;
        render_outputs(model, frequency, controls, samples, nullptr, aux, with_out, true);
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
