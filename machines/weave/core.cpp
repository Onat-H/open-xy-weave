// Every model's engine calls, compiled once: the voice (engine.cpp) and the
// screen (display.cpp) both call them.
#include "core.h"

namespace weave {
Meter meter;

void engine_init(Engines& e, u32 model, bool settle) {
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
        case kParticle: e.large->particle.init(); break;
        case kString: e.large->string.init(); break;
        case kModal: e.modal.init(settle); break;
        case kBassDrum: e.bass_drum.init(); break;
        case kSnareDrum: e.snare_drum.init(); break;
        case kHiHat: e.hi_hat.init(); break;
        case kVirtualAnalogVcf: e.va_vcf.init(); break;
        case kPhaseDistortion: e.phase_distortion.init(); break;
        case kSixOpA: case kSixOpB: case kSixOpC: e.six_op.init(model - kSixOpA); break;
        case kWaveTerrain: e.wave_terrain.init(); break;
        case kStringMachine: e.large->string_machine.init(settle); break;
        default: e.chiptune.init(); break;
    }
}

void engine_prepare(Engines& e, u32 model, const Controls& c, u32 f0) {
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
        case kParticle: e.large->particle.prepare(c, f0); break;
        case kString: e.large->string.prepare(c, f0); break;
        case kModal: e.modal.prepare(c, f0); break;
        case kBassDrum: e.bass_drum.prepare(c, f0); break;
        case kSnareDrum: e.snare_drum.prepare(c, f0); break;
        case kHiHat: e.hi_hat.prepare(c, f0); break;
        case kVirtualAnalogVcf: e.va_vcf.prepare(c, f0); break;
        case kPhaseDistortion: e.phase_distortion.prepare(c, f0); break;
        case kSixOpA: case kSixOpB: case kSixOpC: e.six_op.prepare(c, f0); break;
        case kWaveTerrain: e.wave_terrain.prepare(c, f0); break;
        case kStringMachine: e.large->string_machine.prepare(c, f0); break;
        default: e.chiptune.prepare(c, f0); break;
    }
}

void engine_render(Engines& e, u32 model, unsigned chunk, u32 f0, i32* out, i32* aux, bool want_out, bool want_aux) {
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
        case kParticle: e.large->particle.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kString: e.large->string.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kModal: e.modal.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kBassDrum: e.bass_drum.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kSnareDrum: e.snare_drum.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kHiHat: e.hi_hat.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kVirtualAnalogVcf: e.va_vcf.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kPhaseDistortion: e.phase_distortion.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kSixOpA: case kSixOpB: case kSixOpC: e.six_op.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kWaveTerrain: e.wave_terrain.render(chunk, f0, out, aux, want_out, want_aux); break;
        case kStringMachine: e.large->string_machine.render(chunk, f0, out, aux, want_out, want_aux); break;
        default: e.chiptune.render(chunk, f0, out, aux, want_out, want_aux); break;
    }
}
}
