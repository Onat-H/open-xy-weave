// The two renderers compare.cpp links: upstream Plaits (float) and Weave's
// fixed-point port, each in its own translation unit. Controls are
// harmonics, timbre and morph, 0..1; outputs are OUT and AUX in Plaits' units.
// Models as core.h numbers them: 0 virtual analog, 1 waveshaping, 2 FM,
// 3 grain, 4 additive, 5 wavetable, 6 chord, 7 speech, 8 swarm, 9 noise,
// 10 particle, 11 string, 12 modal, 13 bass drum, 14 snare drum, 15 hi-hat,
// 16 VA-VCF, 17 phase distortion, 18-20 6-op FM banks 1-3, 21 wave terrain,
// 22 string machine, 23 chiptune.
#pragma once

const int kChunk = 16;
const int kBlock = 64;
const int kModels = 24;

double upstream_frequency(double frequency);
void upstream_render(int model, double frequency, const float controls[3], int samples, float* out, float* aux);
// One oscillator alone: 0 VariableShape with sync, 1 VariableSaw, 2 Slope.
// Frequencies in cycles per sample (Q32 for the port), pw and waveshape 0..1.
void upstream_oscillator(int kind, double master, double frequency, float pw, float waveshape, int samples, float* out);
void port_oscillator(int kind, unsigned master, unsigned frequency, float pw, float waveshape, int samples, float* out);
void port_render(int model, unsigned frequency, const float controls[3], int samples, float* out, float* aux);
extern bool port_together;  // both outputs in one render, instead of each alone
// Whether the port has the model yet (core.h's ported()).
bool port_ported(int model);
