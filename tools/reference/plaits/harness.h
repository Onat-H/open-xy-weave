// The two renderers compare.cpp links: upstream Plaits (float) and Weave's
// fixed-point port, each in its own translation unit. Controls are
// harmonics, timbre and morph, 0..1; outputs are OUT and AUX in Plaits' units.
// Models: 0 virtual analog, 1 waveshaping, 2 FM, 3 grain.
#pragma once

const int kChunk = 16;
const int kBlock = 64;

double upstream_frequency(double frequency);
void upstream_render(int model, double frequency, const float controls[3], int samples, float* out, float* aux);
// One oscillator alone: 0 VariableShape with sync, 1 VariableSaw, 2 Slope.
// Frequencies in cycles per sample (Q32 for the port), pw and waveshape 0..1.
void upstream_oscillator(int kind, double master, double frequency, float pw, float waveshape, int samples, float* out);
void port_oscillator(int kind, unsigned master, unsigned frequency, float pw, float waveshape, int samples, float* out);
void port_render(int model, unsigned frequency, const float controls[3], int samples, float* out, float* aux);
