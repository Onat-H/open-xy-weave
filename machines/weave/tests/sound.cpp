// Weave's own sound checks, compiled for the host and run by
// python sdk.py test --machine machines/weave. The comparison with upstream
// Plaits itself is tools/reference/build.py; these hold what the machine
// promises on its own: the declared peak, tuning, silence-free output, no
// DC, deterministic restarts and model changes, at every control corner.
#include "../engine.cpp"
#include "../core.cpp"    // machine.json links them; host tests include their sources
#include "../tables.cpp"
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
    double onset;   // the peak within the first 16 blocks
    double attack;  // their rms
};

// Renders a second at a fixed pitch; the frequency is counted at rising
// zero crossings of the output after a one-pole low-pass.
Run run(double model, double h, double t, double m, double aux, double hz, double eco = 0.0) {
    static weave::Voice voice;
    static weave::Shared shared;
    opxy::i32 parameters[8] = {q31(model), q31(h), q31(t), q31(m), q31(aux), q31(eco), 0, 0};
    opxy::u32 pitch[opxy::block_frames];
    for (unsigned i = 0; i < opxy::block_frames; ++i) pitch[i] = increment(hz);
    opxy::i32 output[opxy::block_frames];
    weave::initialize(voice, shared, 1);
    weave::start(voice, shared, 1);
    double sum = 0.0, squares = 0.0, peak = 0.0, onset = 0.0, attack = 0.0, smooth = 0.0, previous = 0.0;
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
            } else {
                onset = std::fmax(onset, std::fabs(x));
                attack += x * x;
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
    Run r = {std::sqrt(squares / count), sum / count, peak, crossings ? crossings * 44100.0 / (last - first) : 0.0, onset,
             std::sqrt(attack / (16 * opxy::block_frames))};
    return r;
}

// Every control at 0, 0.5 and 1, every model, low and high notes: bounded
// to the declared peak and sounding. As in Plaits, virtual analog's AUX
// cancels itself at harmonics 0.5 (no detune) with an octave-multiple sync,
// grain's OUT is nearly silent with its formant below the note and no bleed
// (timbre 0, harmonics from 0.5); at the top note additive fades its
// partials out before Nyquist and wavetable's differentiated waves are
// quiet, and additive's steepest spectrum centred between two harmonics
// (harmonics 0, timbre 0.5, morph 1) has no gain at all; virtual analog's narrowest notched saws
// (timbre 0, morph above 0.5) carry DC like any narrow pulse, and FM's phase
// feedback (morph above 0.5) settles toward a fixed point, up to -0.8 of full
// scale in Plaits too. VA-VCF's OUT with its cutoff two octaves below the
// note (timbre 0) is quiet, and its unresonant high-pass AUX at the top
// cutoff (harmonics 0.5, timbre 1) passes little of the lowest note; phase
// distortion's OUT without modulation (timbre 0) and its phasor fully bent
// (morph 1) is a sine of a skewed phase, 0.3 to 0.5 of Plaits' full scale
// above zero. The 6-op patches play their own envelopes: the percussive
// ones (6op 1's SOLID BASS at harmonics 0, 6op 2's XYLOPHONE at 0.5 and
// B.DRM-SNAR at 1) die away within tens of milliseconds at morph 0, sixteen
// times their own decay, and B.DRM-SNAR at the top note at morph 0.5 too
// (rate scaling), as in Plaits. Speech's words at 27.5 Hz and timbre 1 are
// over within a fraction of the second, its naive formants at morph 1 lie
// far below a 4186 Hz note's harmonics, and at that note its LPC pitch
// clamps at half the LPC clock, where each glottal pulse restarts after two
// samples and carries DC: all as in Plaits. Swarm's sines at the top note
// fall silent at morph 0, where grains are 1/32 of their period and a spread
// of at least 0.5 lifts the voices past a quarter of the sample rate. Noise
// at timbre 0 clocks its sample and holds at 2 Hz, one or two random levels
// a second: DC, and silent through its band-passes; at the top note its
// 165 Hz clock (timbre 0.5) leaves the filters little to pass. Particle at
// timbre 0.5 and below fires a few impulses a second after the note's first,
// and at timbre 1 with harmonics 1 its band-passes, retuned at every impulse
// down to four octaves below the note, gather DC. All as in Plaits. The DC
// check covers the rest.
void corners() {
    const double steps[] = {0.0, 0.5, 1.0};
    const double notes[] = {27.5, 440.0, 4186.0};
    double worst_peak = 0.0;
    bool sounding = true, centred = true;
    for (int model = 0; model < weave::kModels; ++model)
        if (weave::ported(static_cast<opxy::u32>(model)))
        for (double hz : notes) for (double h : steps) for (double t : steps) for (double m : steps)
            for (double aux : steps) {
                const Run r = run(model_value(model), h, t, m, aux, hz);
                worst_peak = std::fmax(worst_peak, r.peak);
                const bool cancels = (model == weave::kVirtualAnalog && h == 0.5 && aux == 1.0) ||
                                     (model == weave::kGrain && t == 0.0 && h >= 0.5 && aux == 0.0) ||
                                     ((model == weave::kAdditive || model == weave::kWavetable) && hz > 4000.0) ||
                                     (model == weave::kAdditive && h == 0.0 && t == 0.5 && m == 1.0) ||
                                     // At the top note, as in Plaits: chord's divide-down voices,
                                     // inverted upward (timbre from 0.5), sit above 0.125 cycles a
                                     // sample, where Plaits fades them out (4 - 32 f); string machine's
                                     // morph 0.5 registration is mostly square 2', which its octave
                                     // shift above 0.0625 drops, leaving a quiet saw.
                                     (model == weave::kChord && hz > 4000.0 && t >= 0.5 && m <= 0.5) ||
                                     (model == weave::kStringMachine && hz > 4000.0 && m == 0.5) ||
                                     (model == weave::kVirtualAnalogVcf && t == 0.0 && aux == 0.0) ||
                                     (model == weave::kVirtualAnalogVcf && h == 0.5 && t == 1.0 && aux == 1.0 && hz < 100.0) ||
                                     (model == weave::kSixOpA && h == 0.0 && m == 0.0) ||
                                     (model == weave::kSixOpB && h >= 0.5 && (m == 0.0 || (h == 1.0 && m == 0.5 && hz > 4000.0))) ||
                                     (model == weave::kSpeech && hz < 30.0 && h >= 0.5 && t == 1.0) ||
                                     (model == weave::kSpeech && hz > 4000.0 && h == 0.0 && m == 1.0 && aux == 0.0) ||
                                     (model == weave::kSwarm && hz > 4000.0 && h >= 0.5 && m == 0.0 && aux == 1.0) ||
                                     (model == weave::kNoise && (t == 0.0 || (hz > 4000.0 && t == 0.5))) ||
                                     (model == weave::kParticle && t <= 0.5);
                // String and modal are struck once, at the note's start, as
                // in Plaits: AUX, the excitation alone (a noise burst a
                // period long, a filtered impulse), is over within the 16
                // blocks skipped above, and OUT has decayed within a fraction
                // of the averaged second when damped (morph 0), dark (timbre
                // 0) or at either end of the keyboard (a 4 kHz string rings
                // for about 0.1 s even undamped). They are held to sounding
                // at their onset instead: a peak of 0.002 in those 16 blocks.
                const bool struck = model == weave::kString || model == weave::kModal;
                // The drums strike once too, and a short decay leaves little
                // of the second after the first 16 blocks: their attack
                // counts too. Quiet in Plaits too: the shortest 808 kick on
                // the top note (morph 0, OUT), the hi-hat's clocked noise
                // alone (harmonics 1) on the lowest note, held at 16 f0 =
                // 440 Hz under its high-pass at 1.2 kHz and up (timbre from
                // 0.5), and its metallic noise on the top note, 8 kHz and up,
                // far above its 150 Hz band-pass (harmonics and timbre 0).
                const bool drum = model >= weave::kBassDrum && model <= weave::kHiHat;
                const bool quiet = (model == weave::kBassDrum && hz > 4000.0 && m == 0.0 && aux == 0.0) ||
                                   (model == weave::kHiHat && hz < 30.0 && h == 1.0 && t >= 0.5) ||
                                   (model == weave::kHiHat && hz > 4000.0 && h == 0.0 && t == 0.0);
                const bool silent = struck ? r.onset < 0.002 : drum ? std::fmax(r.rms, r.attack) < 0.005 && !quiet
                                                                    : r.rms < 0.005;
                if (silent && !cancels) {
                    sounding = false;
                    std::printf("  silent: model %d, %.1f Hz, h %.1f t %.1f m %.1f aux %.1f\n", model, hz, h, t, m, aux);
                }
                // Wave terrain's heights along an off-centre path, and the
                // sine they modulate, have a mean, and chiptune's square at
                // morph 0 is a 2% pulse: as in Plaits, whose means compare
                // checks (tools/reference) to 0.0001.
                const bool dc_expected = (model == weave::kVirtualAnalog && m != 0.5) || (model == weave::kFm && m > 0.5) ||
                                         model == weave::kWaveTerrain || (model == weave::kChiptune && m == 0.0 && aux < 1.0) ||
                                         (model == weave::kPhaseDistortion && t == 0.0 && m == 1.0) ||
                                         (model == weave::kSpeech && hz > 4000.0 && h >= 0.5) ||
                                         (model == weave::kNoise && t == 0.0) ||
                                         (model == weave::kParticle && h == 1.0 && t == 1.0);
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
    // At Eco the models that halve their rate keep their level, stay in
    // bounds, and the three tuned above stay in tune.
    const int halving[] = {weave::kVirtualAnalog, weave::kWaveshaping, weave::kFm, weave::kGrain, weave::kAdditive,
                           weave::kWavetable, weave::kChord, weave::kVirtualAnalogVcf, weave::kPhaseDistortion,
                           weave::kSixOpA, weave::kSixOpB, weave::kSixOpC, weave::kWaveTerrain, weave::kStringMachine,
                           weave::kChiptune};
    const double notes_eco[] = {55.0, 220.0, 440.0};
    for (int model : halving) {
        check(weave::halves(static_cast<opxy::u32>(model)), "a model listed as halving does not halve");
        for (double hz : notes_eco) {
            const Run full = run(model_value(model), 0.5, 0.5, 0.5, 0.0, hz), eco = run(model_value(model), 0.5, 0.5, 0.5, 0.0, hz, 1.0);
            const bool level = eco.rms > 0.5 * full.rms && eco.rms < 2.0 * full.rms;
            if (!level) std::printf("  Eco, model %d at %.0f Hz: rms %.4f against %.4f\n", model, hz, eco.rms, full.rms);
            check(level && eco.peak <= kPeak / 2147483648.0, "Eco changes a note's level");
        }
    }
    for (double hz : notes_eco) {
        const double va = run(model_value(weave::kVirtualAnalog), 0.5, 0.0, 0.2, 0.0, hz, 1.0).hz;
        const double ws = run(model_value(weave::kWaveshaping), 0.5, 0.0, 0.5, 0.0, hz, 1.0).hz;
        const double fm = run(model_value(weave::kFm), 0.5, 0.0, 0.5, 0.0, hz, 1.0).hz;
        const bool tuned = std::fabs(1200.0 * std::log2(va / hz)) <= 5.0 && std::fabs(1200.0 * std::log2(ws / hz)) <= 5.0 &&
                           std::fabs(1200.0 * std::log2(fm / hz)) <= 5.0;
        if (!tuned) std::printf("  Eco at %.0f Hz: va %.2f, wshp %.2f, fm %.2f Hz\n", hz, va, ws, fm);
        check(tuned, "a note at Eco is out of tune");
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

    // Chord skips the voices off the root while only AUX is heard: a note's
    // AUX, its controls settled, stays exactly the same.
    static weave::Engines alone, together;
    weave::engine_init(alone, weave::kChord);
    weave::engine_init(together, weave::kChord);
    weave::Controls controls = {q31(0.75), q31(0.5), q31(0.5), weave::kTriggerRisingEdge | weave::kTriggerHigh, weave::kAccent};
    bool exact = true;
    for (unsigned block = 0; block < 100; ++block) {
        weave::engine_prepare(alone, weave::kChord, controls, increment(220.0));
        weave::engine_prepare(together, weave::kChord, controls, increment(220.0));
        for (unsigned chunk = 0; chunk < weave::kChunks; ++chunk) {
            opxy::i32 out[weave::kChunk], aux[weave::kChunk], full[weave::kChunk];
            weave::engine_render(alone, weave::kChord, chunk, increment(220.0), out, aux, false, true);
            weave::engine_render(together, weave::kChord, chunk, increment(220.0), out, full, true, true);
            for (unsigned i = 0; i < weave::kChunk; ++i) exact = exact && aux[i] == full[i];
        }
        controls.trigger = weave::kTriggerHigh;
    }
    check(exact, "chord's AUX changes when rendered alone");
}

// The large engines: one lent to each voice of a model that uses one, given
// back when its note ends or its model changes.
void pool() {
    static weave::Voice voices[weave::kLargeEngines];
    static weave::Shared shared;
    opxy::u32 pitch[opxy::block_frames];
    for (unsigned i = 0; i < opxy::block_frames; ++i) pitch[i] = increment(220.0);
    opxy::i32 output[opxy::block_frames];
    const int large[3] = {weave::kParticle, weave::kString, weave::kStringMachine};
    bool distinct = true;
    for (unsigned v = 0; v < weave::kLargeEngines; ++v) {
        opxy::i32 parameters[8] = {q31(model_value(large[v % 3])), 0, q31(0.3), q31(0.2), 0, 0, 0, 0};
        weave::initialize(voices[v], shared, v + 1);
        weave::start(voices[v], shared, v + 1);
        weave::render(voices[v], shared, v + 1, output, parameters, pitch);
        for (unsigned w = 0; w < v; ++w) distinct = distinct && voices[w].engine.large != voices[v].engine.large;
        distinct = distinct && voices[v].engine.large;
    }
    check(distinct && shared.lent == (1u << weave::kLargeEngines) - 1, "voices share a large engine");
    // A model without one gives it back; its next note in a large model takes one again.
    opxy::i32 plain[8] = {q31(model_value(weave::kVirtualAnalog)), 0, 0, 0, 0, 0, 0, 0};
    weave::render(voices[0], shared, 1, output, plain, pitch);
    check(!voices[0].engine.large && shared.lent == (1u << weave::kLargeEngines) - 2, "a model change keeps its large engine");
    for (unsigned v = 0; v < weave::kLargeEngines; ++v) weave::destroy(voices[v], shared, v + 1);
    check(shared.lent == 0, "an ended note keeps its large engine");
}
}

int main() {
    corners();
    tuning();
    behaviour();
    pool();
    if (!failures) std::puts("PASS weave sound checks");
    return failures ? 1 : 0;
}
