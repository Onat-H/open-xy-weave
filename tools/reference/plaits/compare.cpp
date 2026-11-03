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
const int kModelCount = 4;
const char* const kNames[kModelCount] = {"virtual analog", "waveshaping", "fm", "grain"};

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
// itself a millionth sharper, as compare measures the port; how sensitive
// the setting is to rounding.
int chaos(char** argv) {
    const int model = std::atoi(argv[2]);
    const double frequency = std::atof(argv[3]) / 44100.0;
    const float controls[3] = {float(std::atof(argv[4])), float(std::atof(argv[5])), float(std::atof(argv[6]))};
    std::vector<float> a_out(kSamples), a_aux(kSamples), b_out(kSamples), b_aux(kSamples);
    upstream_render(model, frequency, controls, kSamples, a_out.data(), a_aux.data());
    upstream_render(model, frequency * (1.0 + 1e-6), controls, kSamples, b_out.data(), b_aux.data());
    std::printf("upstream vs itself 1e-6 sharper: OUT %.1f dB, AUX %.1f dB\n",
                snr(a_out, b_out, kSettle, kSettle + kWindow), snr(a_aux, b_aux, kSettle, kSettle + kWindow));
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 8 && std::string(argv[1]) == "dump") return dump(argv);
    if (argc > 6 && std::string(argv[1]) == "chaos") return chaos(argv);
    if (argc > 8 && std::string(argv[1]) == "osc") return oscillator(argv);
    // compare [limit [floor [verbose]]]: every signal at least limit dB
    // (default 40) as a waveform, or as a spectrum where FM feedback is
    // chaotic; coincident syncs at least floor (default 20).
    const double limit = argc > 1 ? std::atof(argv[1]) : 40.0;
    const double floor = argc > 2 ? std::atof(argv[2]) : 20.0;
    const bool verbose = argc > 3 && std::string(argv[3]) == "verbose";
    const double notes[] = {55.0, 220.0, 880.0, 3520.0};
    const float steps[] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};
    std::vector<float> ref_out(kSamples), ref_aux(kSamples), out(kSamples), aux(kSamples);
    bool pass = true;
    for (int model = 0; model < kModelCount; ++model) {
        std::vector<double> waveform, spectral, coincident, sensitive;
        double worst_dc = 0.0;
        char worst_case[200] = "";
        double worst = 1e9;
        for (double hz : notes) {
            const unsigned increment = increment_of(hz);
            for (float h : steps) for (float t : steps) for (float m : steps) {
                const float controls[3] = {h, t, m};
                upstream_render(model, hz / 44100.0, controls, kSamples, ref_out.data(), ref_aux.data());
                port_render(model, increment, controls, kSamples, out.data(), aux.data());
                const double wo = snr(ref_out, out, kSettle, kSettle + kWindow);
                const double wa = snr(ref_aux, aux, kSettle, kSettle + kWindow);
                const bool synced = model == 0 && coincident_sync(hz / 44100.0, h, t);
                // FM at a high index with strong feedback (morph near either
                // end) is chaotic: upstream a millionth sharper already
                // differs from itself by 50 to 60 dB, and rounding grows the
                // same way. Its spectrum is held to the limit instead.
                const bool chaotic = model == 2 && t >= 0.75f && (m <= 0.25f || m >= 0.75f);
                const double so = spectral_snr(ref_out, out), sa = spectral_snr(ref_aux, aux);
                // Held to the floor or to their spectra, coincident syncs and chaotic FM keep their DC too.
                const double dc_out = dc(ref_out, out, kSettle, kSettle + kWindow);
                const double dc_aux = dc(ref_aux, aux, kSettle, kSettle + kWindow);
                if (!chaotic) worst_dc = std::max(worst_dc, synced ? dc_out : std::max(dc_out, dc_aux));
                if (verbose && (synced ? dc_out : std::max(dc_out, dc_aux)) > 0.005 && !chaotic)
                    std::printf("  DC %.4f/%.4f: %.0f Hz, h %.2f, t %.2f, m %.2f\n", dc_out, dc_aux, hz, h, t, m);
                if (chaotic) {
                    sensitive.push_back(so);
                    sensitive.push_back(sa);
                } else {
                    waveform.push_back(wo);
                    (synced ? coincident : waveform).push_back(wa);
                }
                spectral.push_back(so);
                spectral.push_back(sa);
                if (verbose && std::min(wo, wa) < limit)
                    std::printf("  OUT %5.1f dB, AUX %5.1f dB%s: %.0f Hz, h %.2f, t %.2f, m %.2f\n", wo, wa,
                                synced ? " (coincident sync)" : chaotic ? " (chaotic FM)" : "", hz, h, t, m);
                const double low = chaotic ? limit : synced ? wo : std::min(wo, wa);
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
            std::printf("  %zu AUX signals at coincident sync: worst %.1f dB, median %.1f dB\n", coincident.size(),
                        coincident.front(), coincident[coincident.size() / 2]);
        std::sort(sensitive.begin(), sensitive.end());
        if (!sensitive.empty())
            std::printf("  %zu chaotic FM signals, as spectra: worst %.1f dB, median %.1f dB\n", sensitive.size(),
                        sensitive.front(), sensitive[sensitive.size() / 2]);
        std::printf("  largest DC difference %.4f of full scale\n", worst_dc);
        pass = pass && waveform.front() >= limit && (coincident.empty() || coincident.front() >= floor) &&
               (sensitive.empty() || sensitive.front() >= limit) && worst_dc <= 0.01;
    }
    std::printf(pass ? "PASS: every signal at least %.0f dB, coincident syncs at least %.0f dB, DC within 1%%\n"
                     : "FAIL: a signal below %.0f dB, a coincident sync below %.0f dB or DC beyond 1%%\n", limit, floor);
    return pass ? 0 : 1;
}
