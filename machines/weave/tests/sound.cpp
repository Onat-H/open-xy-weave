// Weave's own sound checks, compiled for the host and run by
// python sdk.py test --machine machines/weave. The comparison with upstream
// Plaits itself is tools/reference/build.py; these hold what the machine
// promises on its own: the declared peak, tuning, silence-free output, no
// DC, deterministic restarts and model changes, at every control corner.
#include "../engine.cpp"
#include "../tables.cpp"  // machine.json links it; host tests include their sources
#include <cmath>
#include <cstdio>

namespace {
const opxy::i32 kPeak = 488570880;  // definition.json outputPeakQ31
const unsigned kBlocks = 690;       // about a second
int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL %s\n", what);
        ++failures;
    }
}

opxy::i32 q31(double x) { return x >= 1.0 ? 0x7fffffff : static_cast<opxy::i32>(x * 2147483648.0); }
// The Model control at the middle of a model's choice.
double model_value(int model) { return (model + 0.5) / weave::kModels; }
opxy::u32 increment(double hz) { return static_cast<opxy::u32>(hz / 44100.0 * 4294967296.0); }

struct Run {
    double rms, dc, peak, hz;
};

// Renders a second at a fixed pitch; the frequency is counted at rising
// zero crossings of the output after a one-pole low-pass.
Run run(double model, double h, double t, double m, double aux, double hz) {
    static weave::Voice voice;
    static weave::Shared shared;
    opxy::i32 parameters[8] = {q31(model), q31(h), q31(t), q31(m), q31(aux), 0, 0, 0};
    opxy::u32 pitch[opxy::block_frames];
    for (unsigned i = 0; i < opxy::block_frames; ++i) pitch[i] = increment(hz);
    opxy::i32 output[opxy::block_frames];
    weave::initialize(voice, shared, 1);
    weave::start(voice, shared, 1);
    double sum = 0.0, squares = 0.0, peak = 0.0, smooth = 0.0, previous = 0.0;
    double first = -1.0, last = -1.0;
    int crossings = 0;
    const double pole = 1.0 - std::exp(-2.0 * M_PI * hz * 1.5 / 44100.0);
    for (unsigned block = 0; block < kBlocks; ++block) {
        weave::render(voice, shared, 1, output, parameters, pitch);
        for (unsigned i = 0; i < opxy::block_frames; ++i) {
            const double x = output[i] / 2147483648.0;
            const double n = block * opxy::block_frames + i;
            if (block >= 16) {  // past the start
                sum += x;
                squares += x * x;
                peak = std::fmax(peak, std::fabs(output[i]) / 2147483648.0);
            }
            smooth += pole * (x - smooth);
            if (block >= 16 && previous < 0.0 && smooth >= 0.0) {
                if (first < 0.0) first = n;
                else ++crossings;
                last = n;
            }
            previous = smooth;
        }
    }
    const double count = (kBlocks - 16) * opxy::block_frames;
    Run r = {std::sqrt(squares / count), sum / count, peak, crossings ? crossings * 44100.0 / (last - first) : 0.0};
    return r;
}

// Every control at 0, 0.5 and 1, every model, low and high notes: bounded
// to the declared peak and sounding. As in Plaits, virtual analog's AUX
// cancels itself at harmonics 0.5 (no detune) with an octave-multiple sync,
// grain's OUT is nearly silent with its formant below the note and no bleed
// (timbre 0, harmonics from 0.5); virtual analog's narrowest notched saws
// (timbre 0, morph above 0.5) carry DC like any narrow pulse, and FM's phase
// feedback (morph above 0.5) settles toward a fixed point, up to -0.8 of full
// scale in Plaits too. The DC check covers the rest.
void corners() {
    const double steps[] = {0.0, 0.5, 1.0};
    const double notes[] = {27.5, 440.0, 4186.0};
    double worst_peak = 0.0;
    bool sounding = true, centred = true;
    for (int model = 0; model < weave::kModels; ++model)
        for (double hz : notes) for (double h : steps) for (double t : steps) for (double m : steps)
            for (double aux : steps) {
                const Run r = run(model_value(model), h, t, m, aux, hz);
                worst_peak = std::fmax(worst_peak, r.peak);
                const bool cancels = (model == weave::kVirtualAnalog && h == 0.5 && aux == 1.0) ||
                                     (model == weave::kGrain && t == 0.0 && h >= 0.5 && aux == 0.0);
                if (r.rms < 0.005 && !cancels) {
                    sounding = false;
                    std::printf("  silent: model %d, %.1f Hz, h %.1f t %.1f m %.1f aux %.1f\n", model, hz, h, t, m, aux);
                }
                const bool dc_expected = (model == weave::kVirtualAnalog && m != 0.5) || (model == weave::kFm && m > 0.5);
                if (!dc_expected && std::fabs(r.dc) > 0.05) {
                    centred = false;
                    std::printf("  dc %.3f: model %d, %.1f Hz, h %.1f t %.1f m %.1f aux %.1f\n", r.dc, model, hz, h, t, m, aux);
                }
            }
    check(worst_peak <= kPeak / 2147483648.0, "above the declared peak");
    check(sounding, "a control corner is silent");
    check(centred, "a control corner has a DC offset above 5% of full scale");
}

// A saw (virtual analog, unison, morph 0.2), a near-triangle (waveshaping
// through its linear shaper) and a sine (FM without index) play the note
// within 5 cents.
void tuning() {
    const double notes[] = {55.0, 220.0, 440.0, 1760.0};
    for (double hz : notes) {
        const Run va = run(model_value(weave::kVirtualAnalog), 0.5, 0.0, 0.2, 0.0, hz);
        const Run ws = run(model_value(weave::kWaveshaping), 0.5, 0.0, 0.5, 0.0, hz);
        const Run fm = run(model_value(weave::kFm), 0.5, 0.0, 0.5, 0.0, hz);
        const double cents_va = 1200.0 * std::log2(va.hz / hz), cents_ws = 1200.0 * std::log2(ws.hz / hz);
        const double cents_fm = 1200.0 * std::log2(fm.hz / hz);
        const bool tuned = std::fabs(cents_va) <= 5.0 && std::fabs(cents_ws) <= 5.0 && std::fabs(cents_fm) <= 5.0;
        if (!tuned)
            std::printf("  %.0f Hz: va %+.2f, wshp %+.2f, fm %+.2f cents\n", hz, cents_va, cents_ws, cents_fm);
        check(tuned, "a note is out of tune");
    }
}

// The same note twice renders the same samples; changing model mid-note
// and extreme pitches stay bounded; Aux changes the sound.
void behaviour() {
    static weave::Voice voice;
    static weave::Shared shared;
    opxy::i32 parameters[8] = {0, q31(0.5), q31(0.5), q31(0.5), 0, 0, 0, 0};
    opxy::u32 pitch[opxy::block_frames];
    static opxy::i32 a[20][opxy::block_frames], b[opxy::block_frames];
    for (unsigned i = 0; i < opxy::block_frames; ++i) pitch[i] = increment(330.0);
    weave::initialize(voice, shared, 1);
    bool same = true;
    for (int note = 0; note < 2; ++note) {
        weave::start(voice, shared, 1);
        for (unsigned block = 0; block < 20; ++block) {
            weave::render(voice, shared, 1, note ? b : a[block], parameters, pitch);
            if (note)
                for (unsigned i = 0; i < opxy::block_frames; ++i) same = same && a[block][i] == b[i];
        }
    }
    check(same, "a restarted note renders differently");

    bool bounded = true;
    for (unsigned block = 0; block < 2000; ++block) {
        parameters[0] = q31(model_value((block / 50) % weave::kModels));  // model changes every 50 blocks
        parameters[1] = q31((block % 97) / 96.0);
        parameters[2] = q31((block % 89) / 88.0);
        parameters[3] = q31((block % 83) / 82.0);
        parameters[4] = q31((block % 7) / 6.0);
        for (unsigned i = 0; i < opxy::block_frames; ++i)
            pitch[i] = block < 500 ? 1u : block < 1000 ? 0x7fffffffu + i : increment(20.0 + block);
        weave::render(voice, shared, 1, b, parameters, pitch);
        for (unsigned i = 0; i < opxy::block_frames; ++i) bounded = bounded && b[i] >= -kPeak && b[i] <= kPeak;
    }
    check(bounded, "model changes, sweeps or extreme pitches leave the declared peak");

    const Run out = run(0.0, 0.5, 0.7, 0.6, 0.0, 220.0), aux = run(0.0, 0.5, 0.7, 0.6, 1.0, 220.0);
    check(std::fabs(out.rms - aux.rms) > 0.001, "Aux does not change the sound");
}
}

int main() {
    corners();
    tuning();
    behaviour();
    if (!failures) std::puts("PASS weave sound checks");
    return failures ? 1 : 0;
}
