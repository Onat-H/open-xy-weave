// The loom's own checks, compiled for the host and run by
// python sdk.py test --machine machines/weave: every frame valid, the weft's
// outline points distinct (the device merges repeated ones), the shuttle's run
// from the left post to rest, a fabric row per note, reduced motion, the pull
// arcs counting Timbre and the frame showing the model.
#include "../display.cpp"
#include "../core.cpp"    // machine.json links them; host tests include their sources
#include "../tables.cpp"
#include <cstdio>

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL %s\n", what);
        ++failures;
    }
}

opxy::i32 q31(double x) { return x >= 1.0 ? 0x7fffffff : static_cast<opxy::i32>(x * 2147483648.0); }
double model_value(int model) { return (model + 0.5) / weave::kModels; }

bool distinct(const weave::Frame& frame) {
    for (unsigned p = 0; p < weave::Frame::path_count; ++p)
        for (unsigned i = 0; i < weave::Frame::point_count; ++i)
            for (unsigned j = i + 1; j < weave::Frame::point_count; ++j)
                if (frame.paths[p].points[i].x == frame.paths[p].points[j].x &&
                    frame.paths[p].points[i].y == frame.paths[p].points[j].y) return false;
    return true;
}

bool hidden(const weave::Frame& frame, unsigned node) {
    return frame.nodes[node].x == opxy::draw::hidden_x * opxy::draw::unit;
}

struct Screen {
    weave::DisplayState state;
    weave::Frame frame;
    opxy::draw::Input input;

    Screen(double model, double h, double t, double m, double aux) : state(), frame(), input() {
        input.slots[0] = q31(model);
        input.slots[1] = q31(h);
        input.slots[2] = q31(t);
        input.slots[3] = q31(m);
        input.slots[4] = q31(aux);
        input.elapsed = 17;  // a 60 Hz frame, Q10 seconds
        input.track = 1;
        weave::display_reset(state);
    }
    void frames(unsigned count) {
        for (unsigned i = 0; i < count; ++i) weave::display(state, input, frame);
    }
};

// Every control at 0, 0.5 and 1, every model, at rest and mid-run.
void corners() {
    const double steps[] = {0.0, 0.5, 1.0};
    bool valid = true, separate = true;
    for (int model = 0; model < weave::kModels; ++model)
        for (double h : steps) for (double t : steps) for (double m : steps) for (double aux : steps) {
            Screen screen(model_value(model), h, t, m, aux);
            screen.frames(2);
            valid = valid && opxy::draw::valid(screen.frame);
            separate = separate && distinct(screen.frame);
            screen.input.note_serial = 1;
            screen.frames(2);
            valid = valid && opxy::draw::valid(screen.frame);
            separate = separate && distinct(screen.frame);
        }
    check(valid, "an invalid frame at a control corner");
    check(separate, "a weft outline repeats a point");
}

void motion() {
    Screen screen(0.0, 0.5, 0.5, 0.5, 0.0);
    screen.frames(3);
    const opxy::i32 rest = screen.frame.nodes[weave::kShuttle].x, row = screen.frame.nodes[weave::kFabric].y;
    screen.input.note_serial = 1;
    screen.frames(1);
    check(screen.frame.nodes[weave::kShuttle].x == 2 * opxy::draw::unit, "a note does not start the shuttle at the left post");
    check(screen.frame.nodes[weave::kFabric].y == row + 4 * opxy::draw::unit, "a note does not weave a fabric row");
    screen.frames(1);
    check(screen.frame.nodes[weave::kShuttle].x > 2 * opxy::draw::unit, "the shuttle does not move");
    screen.frames(10);
    check(screen.frame.nodes[weave::kShuttle].x == rest, "the shuttle does not come to rest within 0.15 s");

    Screen still(0.0, 0.5, 0.5, 0.5, 0.0);
    still.input.reduced_motion = 1;
    still.frames(2);
    still.input.note_serial = 1;
    still.frames(1);
    check(still.frame.nodes[weave::kShuttle].x == rest, "reduced motion still runs the shuttle");

    Screen other_track(0.0, 0.5, 0.5, 0.5, 0.0);
    other_track.frames(2);
    other_track.input.track = 2;
    other_track.input.note_serial = 5;
    other_track.frames(1);
    check(other_track.frame.nodes[weave::kShuttle].x == rest, "a track change counts as a note");
}

void controls() {
    for (int arcs = 0; arcs <= 3; ++arcs) {
        const double timbre[] = {0.0, 0.25, 0.6, 1.0};
        Screen screen(0.0, 0.5, timbre[arcs], 0.5, 0.0);
        screen.frames(1);
        int shown = 0;
        for (unsigned a = 0; a < weave::kArcCount; ++a) shown += !hidden(screen.frame, weave::kArcs + a);
        check(shown == arcs, "the pull arcs do not count Timbre");
    }
    // Each model shows its own beam, and only that one: fm's two rails, one node each for the rest.
    for (int model = 0; model < weave::kModels; ++model) {
        Screen screen(model_value(model), 0.5, 0.5, 0.5, 0.0);
        screen.frames(1);
        bool own = true;
        for (unsigned node = weave::kBeamFlat; node < weave::kBeamLater + weave::kModels - 6; ++node) {
            const bool beam = node == weave::kBeamFlat || node == weave::kBeamArch || node >= weave::kBeamDouble;
            if (!beam) continue;
            const bool mine = model == weave::kFm ? node == weave::kBeamDouble || node == weave::kBeamDouble + 1
                            : model == weave::kVirtualAnalog ? node == weave::kBeamFlat
                            : model == weave::kWaveshaping ? node == weave::kBeamArch
                            : model == weave::kGrain ? node == weave::kBeamComb
                            : model == weave::kAdditive ? node == weave::kBeamBars
                            : model == weave::kWavetable ? node == weave::kBeamSteps
                            : node == weave::kBeamLater + static_cast<unsigned>(model) - 6;
            own = own && hidden(screen.frame, node) != mine;
        }
        check(own, "a model does not show its own beam alone");
    }
    // FM's warp counts its ratio: more threads for a higher modulator.
    Screen low(model_value(weave::kFm), 0.0, 0.5, 0.5, 0.0), high(model_value(weave::kFm), 1.0, 0.5, 0.5, 0.0);
    low.frames(1);
    high.frames(1);
    unsigned low_threads = 0, high_threads = 0;
    for (unsigned k = 0; k < weave::kWarpCount; ++k) {
        low_threads += !hidden(low.frame, weave::kWarp + k);
        high_threads += !hidden(high.frame, weave::kWarp + k);
    }
    check(low_threads < high_threads, "FM's warp does not count its ratio");
    // Wavetable's warp counts the bank Harmonic reads.
    Screen first(model_value(weave::kWavetable), 0.0, 0.5, 0.5, 0.0), last_bank(model_value(weave::kWavetable), 0.5, 0.5, 0.5, 0.0);
    first.frames(1);
    last_bank.frames(1);
    unsigned first_threads = 0, last_threads = 0;
    for (unsigned k = 0; k < weave::kWarpCount; ++k) {
        first_threads += !hidden(first.frame, weave::kWarp + k);
        last_threads += !hidden(last_bank.frame, weave::kWarp + k);
    }
    check(first_threads == 8 && last_threads == 32, "Wavetable's warp does not count its bank");
    Screen unison(0.0, 0.5, 0.5, 0.5, 0.0), detuned(0.0, 1.0, 0.5, 0.5, 0.0);
    unison.frames(1);
    detuned.frames(1);
    check(unison.frame.nodes[weave::kWarp].x == unison.frame.nodes[weave::kWarp + 1].x &&
          detuned.frame.nodes[weave::kWarp + 1].x - detuned.frame.nodes[weave::kWarp].x >= 4 * opxy::draw::unit,
          "Harmonic does not split the warp");
    Screen out(0.0, 0.5, 0.5, 0.5, 0.0), aux(0.0, 0.5, 0.5, 0.5, 1.0);
    out.frames(1);
    aux.frames(1);
    check(out.frame.nodes[0].shade == weave::kHeard && out.frame.nodes[weave::kBeads].shade == weave::kBeadQuiet &&
          aux.frame.nodes[0].shade == weave::kQuiet && aux.frame.nodes[weave::kBeads].shade == weave::kBeadHeard,
          "Aux does not show which output is heard");
}
}

int main() {
    corners();
    motion();
    controls();
    if (!failures) std::puts("PASS weave display checks");
    return failures ? 1 : 0;
}
