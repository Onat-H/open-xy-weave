#pragma once
#include <opxy/audio.hpp>
#include "engines.h"

namespace weave {
// Plaits' models ported so far, in the Model control's order.
enum Model { kVirtualAnalog, kWaveshaping, kModels };

// The Model control's choice, as definition.json's enum quantizes it.
inline u32 model_from(i32 q31) {
    const u32 model = (static_cast<u32>(unipolar(q31)) >> 16) * kModels >> 15;
    return model < kModels ? model : kModels - 1;
}

// One Plaits voice: the selected model's engine. Changing model restarts it.
struct Voice {
    u32 model;
    union {
        VirtualAnalogEngine virtual_analog;
        WaveshapingEngine waveshaping;
    };
};
// State shared by every voice; empty when voices share nothing.
struct Shared {};
}
