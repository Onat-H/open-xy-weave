#pragma once
#include <opxy/audio.hpp>
#include "engines.h"

namespace weave {
// Plaits' models ported so far, in the Model control's order.
enum Model { kVirtualAnalog, kWaveshaping, kModels };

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
