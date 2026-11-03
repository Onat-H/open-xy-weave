#pragma once
#include <opxy/audio.hpp>
#include "engines.h"
#include "fm.h"
#include "grain.h"

namespace weave {
// Plaits' models ported so far, in the Model control's order (Plaits' own).
enum Model { kVirtualAnalog, kWaveshaping, kFm, kGrain, kModels };

// The Model control's choice, as definition.json's enum quantizes it.
inline u32 model_from(i32 q31) {
    const u32 model = (static_cast<u32>(unipolar(q31)) >> 16) * kModels >> 15;
    return model < kModels ? model : kModels - 1;
}

// Every model's engine; only the selected one runs. The voice, the display
// and the comparison with upstream all drive it through these three calls.
union Engines {
    VirtualAnalogEngine virtual_analog;
    WaveshapingEngine waveshaping;
    FmEngine fm;
    GrainEngine grain;
};

inline void engine_init(Engines& e, u32 model) {
    switch (model) {
        case kVirtualAnalog: e.virtual_analog.init(); break;
        case kWaveshaping: e.waveshaping.init(); break;
        case kFm: e.fm.init(); break;
        default: e.grain.init(); break;
    }
}

// Once per block; f0 is the block's first pitch.
inline void engine_prepare(Engines& e, u32 model, const Controls& c, u32 f0) {
    switch (model) {
        case kVirtualAnalog: e.virtual_analog.prepare(c); break;
        case kWaveshaping: e.waveshaping.prepare(c, f0); break;
        case kFm: e.fm.prepare(c, f0); break;
        default: e.grain.prepare(c, f0); break;
    }
}

// One 16-sample chunk of OUT and AUX, Q29.
inline void engine_render(Engines& e, u32 model, unsigned chunk, u32 f0, i32* out, i32* aux,
                          bool want_out, bool want_aux) {
    switch (model) {
        case kVirtualAnalog: e.virtual_analog.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kWaveshaping: e.waveshaping.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kFm: e.fm.render(chunk, f0, out, aux, want_out, want_aux); break;
        default: e.grain.render(chunk, f0, out, aux, want_out, want_aux); break;
    }
}

// One Plaits voice: the selected model's engine. Changing model restarts it.
struct Voice {
    u32 model;
    Engines engine;
};
// State shared by every voice; empty when voices share nothing.
struct Shared {};
}
