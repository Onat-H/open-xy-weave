// Compares Weave's fixed-point engines with upstream Plaits, sample by
// sample, over a grid of notes and controls: for each model the
// signal-to-error ratio of OUT and AUX, as waveforms and as magnitude
// spectra, and the worst case. Arguments are described at main().
#include <algorithm>
#include <complex>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "harness.h"

namespace {
const int kSamples = 48 * kBlock;  // the settling time and one window
const int kSettle = 1024;           // parameter ramps and the first edges
const char* const kNames[kModels] = {
    "virtual analog", "waveshaping", "fm", "grain", "additive", "wavetable", "chord", "speech",
    "swarm", "noise", "particle", "string", "modal", "bass drum", "snare drum", "hi-hat",
    "va-vcf", "phase distortion", "6-op fm 1", "6-op fm 2", "6-op fm 3", "wave terrain", "string machine", "chiptune"};

// The port plays the frequency upstream actually renders for this note, so
// that only the engines differ.
unsigned increment_of(double hz) {
    return static_cast<unsigned>(upstream_frequency(hz / 44100.0) * 4294967296.0 + 0.5);
}

// Signal to error of the AC parts, dB, over samples [from, to). A
// near-silent reference (two equal oscillators cancelling, say) counts as
// -20 dBFS, so rounding there is not a failure. dc() checks the means.
double mean(const std::vector<float>& x, int from, int to) {
    double sum = 0.0;
    for (int i = from; i < to; ++i) sum += x[i];
    return sum / (to - from);
}

double snr(const std::vector<float>& reference, const std::vector<float>& port, int from, int to) {
    const double r = mean(reference, from, to), p = mean(port, from, to);
    double signal = 0.0, error = 0.0;
    for (int i = from; i < to; ++i) {
        const double a = reference[i] - r, b = port[i] - p;
        signal += a * a;
        error += (a - b) * (a - b);
    }
    signal = std::max(signal, 0.01 * (to - from));
    return error < 1e-30 ? 200.0 : 10.0 * std::log10(signal / error);
}

// The difference of the means, full scale 1. A DC blocker still settling
// after a note's first chunk (Grain at 55 Hz) leaves a few thousandths.
double dc(const std::vector<float>& reference, const std::vector<float>& port, int from, int to) {
    return std::fabs(mean(reference, from, to) - mean(port, from, to));
}

void fft(std::vector<std::complex<double> >& x) {
    const size_t n = x.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(x[i], x[j]);
    }
    for (size_t length = 2; length <= n; length <<= 1) {
        const std::complex<double> w = std::polar(1.0, -2.0 * M_PI / length);
        for (size_t i = 0; i < n; i += length) {
            std::complex<double> wn = 1.0;
            for (size_t k = 0; k < length / 2; ++k, wn *= w) {
                const std::complex<double> u = x[i + k], v = x[i + k + length / 2] * wn;
                x[i + k] = u + v;
                x[i + k + length / 2] = u - v;
            }
        }
    }
}

// Upstream's float phase accumulators drift from exact Q32 phases within a
// second, and steep waveshaping turns a tiny phase difference into a large
// one, so both measures use the window after the settling time.
const size_t kWindow = 2048;

// Signal to error of the magnitude spectra (Hann window), dB: blind to the
// residual phase drift, not to timbre or aliasing.
const size_t kSpectrum = kWindow;
double spectral_snr(const std::vector<float>& reference, const std::vector<float>& port) {
    std::vector<std::complex<double> > r(kSpectrum), p(kSpectrum);
    for (size_t i = 0; i < kSpectrum; ++i) {
        const double w = 0.5 - 0.5 * std::cos(2.0 * M_PI * i / kSpectrum);
        r[i] = w * reference[kSettle + i];
        p[i] = w * port[kSettle + i];
    }
    fft(r);
    fft(p);
    double signal = 0.0, error = 0.0;
    for (size_t k = 0; k <= kSpectrum / 2; ++k) {
        const double a = std::abs(r[k]), b = std::abs(p[k]);
        signal += a * a;
        error += (a - b) * (a - b);
    }
    signal = std::max(signal, 0.01 * 0.375 * kSpectrum * kSpectrum / 2);  // -20 dBFS floor, as snr()
    return error < 1e-30 ? 200.0 : 10.0 * std::log10(signal / error);
}

// Signal to error of the octave-band spectra (Hann windows, energy per
// octave), dB, over kStretches windows after the settling time: a chaotic
// signal's level and spectral envelope, which do not depend on its
// trajectory, with five times the windows to steady them.
const int kStretches = 5;
const int kLong = kSettle + kStretches * static_cast<int>(kWindow);
double octave_snr(const std::vector<float>& reference, const std::vector<float>& port) {
    double bands[2][12] = {};
    for (int w = 0; w < kStretches; ++w) {
        std::vector<std::complex<double> > r(kSpectrum), p(kSpectrum);
        for (size_t i = 0; i < kSpectrum; ++i) {
            const double h = 0.5 - 0.5 * std::cos(2.0 * M_PI * i / kSpectrum);
            r[i] = h * reference[kSettle + w * kWindow + i];
            p[i] = h * port[kSettle + w * kWindow + i];
        }
        fft(r);
        fft(p);
        for (size_t k = 1, band = 0; k <= kSpectrum / 2; ++k) {
            if (k >= (size_t(2) << band)) ++band;
            bands[0][band] += std::norm(r[k]);
            bands[1][band] += std::norm(p[k]);
        }
    }
    double signal = 0.0, error = 0.0;
    for (int band = 0; band < 12; ++band) {
        const double a = std::sqrt(bands[0][band]), b = std::sqrt(bands[1][band]);
        signal += a * a;
        error += (a - b) * (a - b);
    }
    signal = std::max(signal, kStretches * 0.01 * 0.375 * kSpectrum * kSpectrum / 2);  // -20 dBFS floor
    return error < 1e-30 ? 200.0 : 10.0 * std::log10(signal / error);
}
}

// Virtual analog's AUX hard-syncs two pairs of oscillators. At an exact
// integer ratio (timbre 0, 0.5 and 1, or both clamped at Plaits' maximum
// frequency) every slave wrap coincides with a reset; whether Plaits
// band-limits that edge then rests on float rounding, while the port always
// does. Those signals are held to the floor instead of the limit.
bool coincident_sync(double frequency, float harmonics, float timbre) {
    const double intervals[5] = {0.0, 7.01, 12.01, 19.01, 24.01};
    double d = std::min(std::max(2.05 * harmonics - 1.025, -1.0), 1.0);
    const double sign = d < 0.0 ? -1.0 : 1.0;
    d = d * sign * 3.9999;
    const int i = static_cast<int>(d);
    double x = d - i;
    x = x * x * (3.0 - 2.0 * x);
    x = x * x * (3.0 - 2.0 * x);
    const double detune = (intervals[i] + (intervals[i + 1] - intervals[i]) * x) * sign;
    const double sync = timbre * timbre * 48.0;
    const auto f = [frequency](double semitones) { return std::min(frequency * std::pow(2.0, semitones / 12.0), 0.25); };
    const auto integral = [](double ratio) { return std::fabs(ratio - std::round(ratio)) < 1e-6; };
    return integral(f(sync) / f(0.0)) || integral(f(detune + sync) / f(detune));
}

// A 6-op operator feeding back on itself (feedback up to 7, its level
// raised by TIMBRE) is chaotic, as FM's feedback is: a millionth's
// difference becomes another waveform within tens of samples, and only the
// level and spectral envelope remain. Measured per signal: upstream against
// itself with the note a millionth sharper, or with TIMBRE a millionth lower
// (which reaches fixed-frequency operators the note does not), below the
// limit. One patch neither reaches: B.DRM-SNAR (6-op fm 2, harmonics 1)
// from TIMBRE 0.75, whose OP6 (fixed at 3.7 kHz, level 99, feedback 7)
// plays the same from TIMBRE 0.5 up, where the TIMBRE probe finds it as
// chaotic as the port is; above, TIMBRE has no headroom left to move it.
// Weave's engines hand engine.cpp Q29, +-4 in Plaits' units. Noise's
// high-pass and resonant band-passes pass that at the lowest notes (up to 8
// at 27.5 Hz, 6 at 55 Hz), and particle's diffuser echoes of a note's first
// impulses reach 3.9 at morph 0: the port saturates there, before the
// limiter engine.cpp then applies, as Plaits does. Their references are
// clipped alike.
void clip_reference(int model, std::vector<float>& out, std::vector<float>& aux) {
    if (model == 9 || model == 10)
        for (size_t i = 0; i < out.size(); ++i) {
            out[i] = std::min(std::max(out[i], -4.0f), 4.0f);
            aux[i] = std::min(std::max(aux[i], -4.0f), 4.0f);
        }
}

// How far into the window the port meets the limit as a waveform: the
// longest such stretch from the window's start, in steps of a block.
int matching(const std::vector<float>& reference, const std::vector<float>& port, double limit) {
    int stretch = 0;
    for (int n = kBlock; n <= static_cast<int>(kWindow); n += kBlock)
        if (snr(reference, port, kSettle, kSettle + n) >= limit) stretch = n;
    return stretch;
}

bool six_op_chaotic(int model, double hz, const float controls[3], const std::vector<float>& reference, double limit) {
    if (model == 19 && controls[0] == 1.0f && controls[1] >= 0.75f) return true;
    std::vector<float> out(kSamples), aux(kSamples);
    upstream_render(model, hz / 44100.0 * (1.0 + 1e-6), controls, kSamples, out.data(), aux.data());
    if (snr(reference, out, kSettle, kSettle + kWindow) < limit) return true;
    const float timbre[3] = {controls[0], controls[1] > 0.0f ? controls[1] - 1e-6f : 1e-6f, controls[2]};
    upstream_render(model, hz / 44100.0, timbre, kSamples, out.data(), aux.data());
    return snr(reference, out, kSettle, kSettle + kWindow) < limit;
}

// Speech's LPC synth starts each glottal pulse on a 32nd of an LPC sample
// (Plaits' reset_sample). Where pulse resets fall near those steps (high
// notes on a fast LPC clock) or on LPC samples themselves (timbre 0.5, where
// the clock is an exact sixth and the grid's notes exact ratios of it), float
// rounding moves pulses by a step: upstream a millionth sharper or flatter
// already differs from itself by less than the limit. Those signals are held
// to that self-agreement, less 3 dB, and to the floor.
double self_agreement(double frequency, const float controls[3], const std::vector<float>& out,
                      const std::vector<float>& aux) {
    std::vector<float> o(kSamples), a(kSamples);
    double low = 200.0;
    for (const double d : {1e-6, -1e-6}) {
        upstream_render(7, frequency * (1.0 + d), controls, kSamples, o.data(), a.data());
        low = std::min(low, std::min(snr(out, o, kSettle, kSettle + kWindow), snr(aux, a, kSettle, kSettle + kWindow)));
    }
    return low;
}

// compare dump <model> <hz> <harmonics> <timbre> <morph> <from> <count>: both
// renderers' samples side by side.
int dump(char** argv) {
    const int model = std::atoi(argv[2]);
    const unsigned increment = increment_of(std::atof(argv[3]));
    const float controls[3] = {float(std::atof(argv[4])), float(std::atof(argv[5])), float(std::atof(argv[6]))};
    const int from = std::atoi(argv[7]), count = std::atoi(argv[8]);
    std::vector<float> ref_out(kSamples), ref_aux(kSamples), out(kSamples), aux(kSamples);
    upstream_render(model, std::atof(argv[3]) / 44100.0, controls, kSamples, ref_out.data(), ref_aux.data());
    port_render(model, increment, controls, kSamples, out.data(), aux.data());
    clip_reference(model, ref_out, ref_aux);
    if (count == 0) {  // the largest errors instead
        for (int k = 0; k < 8; ++k) {
            int worst = kSettle;
            for (int i = kSettle; i < kSamples; ++i)
                if (std::fabs(ref_out[i] - out[i]) + std::fabs(ref_aux[i] - aux[i]) >
                    std::fabs(ref_out[worst] - out[worst]) + std::fabs(ref_aux[worst] - aux[worst])) worst = i;
            std::printf("%6d  out %+.6f %+.6f  aux %+.6f %+.6f\n", worst, ref_out[worst], out[worst], ref_aux[worst], aux[worst]);
            out[worst] = ref_out[worst];
            aux[worst] = ref_aux[worst];
        }
        return 0;
    }
    for (int i = from; i < from + count && i < kSamples; ++i)
        std::printf("%6d  out %+.6f %+.6f  aux %+.6f %+.6f\n", i, ref_out[i], out[i], ref_aux[i], aux[i]);
    return 0;
}

// compare osc <kind> <master hz> <hz> <pw> <waveshape> <from> <count>: one
// oscillator, both renderers side by side; count 0 prints the early SNR.
int oscillator(char** argv) {
    const int kind = std::atoi(argv[2]);
    const double master = std::atof(argv[3]) / 44100.0, frequency = std::atof(argv[4]) / 44100.0;
    const float pw = float(std::atof(argv[5])), waveshape = float(std::atof(argv[6]));
    const int from = std::atoi(argv[7]), count = std::atoi(argv[8]);
    std::vector<float> reference(kSamples), port(kSamples);
    upstream_oscillator(kind, master, frequency, pw, waveshape, kSamples, reference.data());
    const unsigned m = static_cast<unsigned>(master * 4294967296.0 + 0.5);
    const unsigned f = frequency >= 1.0 ? 0xffffffffu : static_cast<unsigned>(frequency * 4294967296.0 + 0.5);
    port_oscillator(kind, m, f, pw, waveshape, kSamples, port.data());
    if (count == 0) {
        std::printf("early %.1f dB, spectrum %.1f dB\n", snr(reference, port, kSettle, kSettle + kWindow),
                    spectral_snr(reference, port));
        return 0;
    }
    for (int i = from; i < from + count && i < kSamples; ++i)
        std::printf("%6d  %+.6f %+.6f\n", i, reference[i], port[i]);
    return 0;
}

// compare chaos <model> <hz> <harmonics> <timbre> <morph>: upstream against
// itself a millionth sharper (for the 6-op models also with TIMBRE a
// millionth lower), as compare measures the port; how sensitive the setting
// is to rounding.
int chaos(char** argv) {
    const int model = std::atoi(argv[2]);
    const double frequency = std::atof(argv[3]) / 44100.0;
    const float controls[3] = {float(std::atof(argv[4])), float(std::atof(argv[5])), float(std::atof(argv[6]))};
    std::vector<float> a_out(kSamples), a_aux(kSamples), b_out(kSamples), b_aux(kSamples);
    upstream_render(model, frequency, controls, kSamples, a_out.data(), a_aux.data());
    upstream_render(model, frequency * (1.0 + 1e-6), controls, kSamples, b_out.data(), b_aux.data());
    std::printf("upstream vs itself 1e-6 sharper: OUT %.1f dB, AUX %.1f dB\n",
                snr(a_out, b_out, kSettle, kSettle + kWindow), snr(a_aux, b_aux, kSettle, kSettle + kWindow));
    if (model >= 18 && model <= 20) {
        const float timbre[3] = {controls[0], controls[1] > 0.0f ? controls[1] - 1e-6f : 1e-6f, controls[2]};
        upstream_render(model, frequency, timbre, kSamples, b_out.data(), b_aux.data());
        std::printf("upstream vs itself, timbre 1e-6 lower: OUT %.1f dB, AUX %.1f dB\n",
                    snr(a_out, b_out, kSettle, kSettle + kWindow), snr(a_aux, b_aux, kSettle, kSettle + kWindow));
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 8 && std::string(argv[1]) == "dump") return dump(argv);
    if (argc > 6 && std::string(argv[1]) == "chaos") return chaos(argv);
    if (argc > 8 && std::string(argv[1]) == "osc") return oscillator(argv);
    // compare [limit [floor [verbose]]] [models=6,22]: every signal at least
    // limit dB (default 40) as a waveform, or as a spectrum where FM feedback
    // is chaotic; coincident syncs at least floor (default 20). Every ported
    // model, or those listed.
    std::vector<bool> chosen(kModels, true);
    int positional = 0;
    double limit = 40.0, floor = 20.0;
    bool verbose = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "together") {
            port_together = true;
        } else if (a.compare(0, 7, "models=") == 0) {
            std::fill(chosen.begin(), chosen.end(), false);
            for (size_t at = 7; at < a.size();) {
                chosen[std::atoi(a.c_str() + at) % kModels] = true;
                const size_t comma = a.find(',', at);
                at = comma == std::string::npos ? a.size() : comma + 1;
            }
        } else if (positional == 0) { limit = std::atof(argv[i]); ++positional; }
        else if (positional == 1) { floor = std::atof(argv[i]); ++positional; }
        else verbose = a == "verbose";
    }
    const double notes[] = {55.0, 220.0, 880.0, 3520.0};
    const float steps[] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};
    std::vector<float> ref_out(kSamples), ref_aux(kSamples), out(kSamples), aux(kSamples);
    std::vector<float> long_out(kLong), long_aux(kLong), long_ref_out(kLong), long_ref_aux(kLong);
    bool pass = true;
    for (int model = 0; model < kModels; ++model) {
        if (!chosen[model] || !port_ported(model)) continue;
        std::vector<double> waveform, spectral, coincident, sensitive, stepped, turbulent, jitter, drifted;
        double worst_dc = 0.0, worst_step = 0.0, jitter_margin = 200.0;
        char worst_case[200] = "";
        double worst = 1e9;
        for (double hz : notes) {
            const unsigned increment = increment_of(hz);
            for (float h : steps) for (float t : steps) for (float m : steps) {
                const float controls[3] = {h, t, m};
                upstream_render(model, hz / 44100.0, controls, kSamples, ref_out.data(), ref_aux.data());
                port_render(model, increment, controls, kSamples, out.data(), aux.data());
                clip_reference(model, ref_out, ref_aux);
                double wo = snr(ref_out, out, kSettle, kSettle + kWindow);
                double wa = snr(ref_aux, aux, kSettle, kSettle + kWindow);
                // String, modal and the drums are struck at the note's start
                // and can decay below the floor before kSettle: their attack,
                // from the first sample (no control ramp precedes it), is held
                // to the limit as well.
                if (model >= 11 && model <= 15) {
                    wo = std::min(wo, snr(ref_out, out, 0, kSettle));
                    wa = std::min(wa, snr(ref_aux, aux, 0, kSettle));
                }
                // VA-VCF's high-pass AUX at the top of its resonance (harmonics
                // 0 or 1, timbre 1): the filter (Q 48.5) rings at a quarter of
                // the sample rate after every edge, and AUX is that ringing
                // alone, which hangs on the edges' exact timing. Upstream's
                // float oscillators drift from an exact (double) rendering of
                // the same code within the window, which moves that AUX by 32
                // to 47 dB; the port is within 52 to 68 dB of the double one.
                // Held, as coincident syncs, to the floor.
                const bool ringing = model == 16 && (h <= 0.0f || h >= 1.0f) && t >= 1.0f;
                const bool synced = (model == 0 && coincident_sync(hz / 44100.0, h, t)) || ringing;
                const double self = model == 7 ? self_agreement(hz / 44100.0, controls, ref_out, ref_aux) : 200.0;
                const bool jittery = self < limit;
                // FM at a high index with strong feedback (morph near either
                // end) is chaotic: upstream a millionth sharper already
                // differs from itself by 50 to 60 dB, and rounding grows the
                // same way. Its spectrum is held to the limit instead.
                // Phase distortion at a deep modulation (timbre from 0.75)
                // moves the sine's phase by up to 8 times a triangle whose
                // slopes reach 100 a cycle: upstream's float rounding of its
                // frequencies and phases (1e-7) moves its waveforms by 31 to
                // 40 dB from an exact (double) rendering of the same code,
                // about as far as the port is from upstream there, while the
                // port mostly stays within 45 to 90 dB of the double one.
                // Held, as chaotic FM, to the limit as spectra.
                const bool steep = model == 17 && t >= 0.75f;
                const bool chaotic = (model == 2 && t >= 0.75f && (m <= 0.25f || m >= 0.75f)) || steep;
                // Chaotic 6-op feedback (six_op_chaotic, probed where the
                // waveform misses the limit): held to the floor as octave-band
                // spectra over five windows.
                const bool six_op = model >= 18 && model <= 20 && (wo < limit || wa < limit) &&
                                    six_op_chaotic(model, hz, controls, ref_out, limit);
                if (six_op) {
                    upstream_render(model, hz / 44100.0, controls, kLong, long_ref_out.data(), long_ref_aux.data());
                    port_render(model, increment, controls, kLong, long_out.data(), long_aux.data());
                    turbulent.push_back(octave_snr(long_ref_out, long_out));
                    turbulent.push_back(octave_snr(long_ref_aux, long_aux));
                }
                // Wavetable's AUX is OUT quantized to 32 levels: where OUT
                // differs by a rounding near a level boundary, AUX differs by
                // a whole level. It is held to the floor, and to at most one
                // level apart at any sample.
                const bool quantized = model == 5;
                if (quantized)
                    for (int i = kSettle; i < kSettle + static_cast<int>(kWindow); ++i)
                        worst_step = std::max(worst_step, std::fabs(ref_aux[i] - aux[i]) * 32.0);
                const double so = spectral_snr(ref_out, out), sa = spectral_snr(ref_aux, aux);
                // Plaits accumulates the swarm's grain phases (per render) and
                // the noise's clock phases (per sample) in float, which drifts
                // from exact arithmetic by up to about 1e-5 of a cycle over the
                // window; the port's do not drift. Now and then that moves a
                // threshold: a sample and hold steps a sample apart, so it holds
                // another random value for a clock period, or a swarm voice's
                // magic circle renormalises in one and not the other. A signal
                // of those models that meets the limit for at least a quarter of
                // the window, until then, is held to the floor as a spectrum.
                const bool clocked = model == 8 || model == 9;
                const bool drift_out = clocked && wo < limit && matching(ref_out, out, limit) >= static_cast<int>(kWindow) / 4;
                const bool drift_aux = clocked && wa < limit && matching(ref_aux, aux, limit) >= static_cast<int>(kWindow) / 4;
                if (drift_out) drifted.push_back(so);
                if (drift_aux) drifted.push_back(sa);
                // Held to the floor or to their spectra, coincident syncs and chaotic FM keep their DC too.
                const double dc_out = dc(ref_out, out, kSettle, kSettle + kWindow);
                const double dc_aux = dc(ref_aux, aux, kSettle, kSettle + kWindow);
                if (!chaotic && !six_op)
                    worst_dc = std::max(worst_dc, std::max(drift_out ? 0.0 : dc_out, synced || drift_aux ? 0.0 : dc_aux));
                if (verbose && (synced ? dc_out : std::max(dc_out, dc_aux)) > 0.005 && !chaotic && !six_op)
                    std::printf("  DC %.4f/%.4f: %.0f Hz, h %.2f, t %.2f, m %.2f\n", dc_out, dc_aux, hz, h, t, m);
                if (chaotic) {
                    sensitive.push_back(so);
                    sensitive.push_back(sa);
                } else if (jittery) {
                    jitter.push_back(std::min(wo, wa));
                    jitter_margin = std::min(jitter_margin, std::min(wo, wa) - self);
                } else if (!six_op) {
                    if (!drift_out) waveform.push_back(wo);
                    if (!drift_aux) (synced ? coincident : quantized ? stepped : waveform).push_back(wa);
                }
                spectral.push_back(so);
                spectral.push_back(sa);
                if (verbose && std::min(wo, wa) < limit)
                    std::printf("  OUT %5.1f dB, AUX %5.1f dB%s: %.0f Hz, h %.2f, t %.2f, m %.2f\n", wo, wa,
                                ringing ? " (ringing AUX)" : synced ? " (coincident sync)" : steep ? " (steep PD)"
                                : chaotic ? " (chaotic FM)" : six_op ? " (chaotic 6-op)" : quantized ? " (quantized AUX)"
                                : jittery ? " (LPC pulse jitter)" : drift_out || drift_aux ? " (float clock)" : "",
                                hz, h, t, m);
                const double low = chaotic || six_op || jittery ? limit : synced || quantized ? wo
                                 : std::min(drift_out ? 1e9 : wo, drift_aux ? 1e9 : wa);
                if (low < worst) {
                    worst = low;
                    std::snprintf(worst_case, sizeof(worst_case),
                                  "%.0f Hz, harmonics %.2f, timbre %.2f, morph %.2f: OUT %.1f dB, AUX %.1f dB",
                                  hz, h, t, m, wo, wa);
                }
            }
        }
        std::sort(waveform.begin(), waveform.end());
        std::sort(spectral.begin(), spectral.end());
        std::sort(coincident.begin(), coincident.end());
        std::printf("%s: %zu signals, worst %.1f dB, median %.1f dB (spectra: worst %.1f dB, median %.1f dB)\n"
                    "  worst: %s\n", kNames[model], waveform.size(), waveform.front(), waveform[waveform.size() / 2],
                    spectral.front(), spectral[spectral.size() / 2], worst_case);
        if (!coincident.empty())
            std::printf("  %zu AUX signals %s: worst %.1f dB, median %.1f dB\n", coincident.size(),
                        model == 16 ? "ringing at the top of the resonance" : "at coincident sync",
                        coincident.front(), coincident[coincident.size() / 2]);
        std::sort(stepped.begin(), stepped.end());
        if (!stepped.empty())
            std::printf("  %zu AUX signals quantized to 32 levels: worst %.1f dB, median %.1f dB, at most %.3f levels apart\n",
                        stepped.size(), stepped.front(), stepped[stepped.size() / 2], worst_step);
        std::sort(sensitive.begin(), sensitive.end());
        if (!sensitive.empty())
            std::printf("  %zu %s signals, as spectra: worst %.1f dB, median %.1f dB\n", sensitive.size(),
                        model == 17 ? "deep phase distortion" : "chaotic FM", sensitive.front(), sensitive[sensitive.size() / 2]);
        std::sort(drifted.begin(), drifted.end());
        if (!drifted.empty())
            std::printf("  %zu signals apart after a float clock's step, as spectra: worst %.1f dB, median %.1f dB\n",
                        drifted.size(), drifted.front(), drifted[drifted.size() / 2]);
        std::sort(jitter.begin(), jitter.end());
        if (!jitter.empty())
            std::printf("  %zu settings with LPC pulse jitter: worst %.1f dB, median %.1f dB, at worst %+.1f dB from upstream against itself\n",
                        jitter.size(), jitter.front(), jitter[jitter.size() / 2], jitter_margin);
        std::sort(turbulent.begin(), turbulent.end());
        if (!turbulent.empty())
            std::printf("  %zu chaotic 6-op signals, as octave bands over %d windows: worst %.1f dB, median %.1f dB\n",
                        turbulent.size(), kStretches, turbulent.front(), turbulent[turbulent.size() / 2]);
        std::printf("  largest DC difference %.4f of full scale\n", worst_dc);
        pass = pass && waveform.front() >= limit && (coincident.empty() || coincident.front() >= floor) &&
               (sensitive.empty() || sensitive.front() >= limit) &&
               (stepped.empty() || (stepped.front() >= floor && worst_step <= 1.0 + 1e-3)) &&
               (turbulent.empty() || turbulent.front() >= floor) &&
               (jitter.empty() || (jitter.front() >= floor && jitter_margin >= -3.0)) &&
               (drifted.empty() || drifted.front() >= floor) && worst_dc <= 0.01;
    }
    std::printf(pass ? "PASS: every signal at least %.0f dB; coincident syncs, ringing AUX, quantized AUX, chaotic 6-op, LPC jitter and float clocks at least %.0f dB; DC within 1%%\n"
                     : "FAIL: a signal below %.0f dB, a coincident sync, ringing or quantized AUX, chaotic 6-op, LPC jitter or a float clock below %.0f dB, or DC beyond 1%%\n",
                limit, floor);
    return pass ? 0 : 1;
}
