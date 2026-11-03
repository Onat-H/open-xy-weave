// The loom's own checks, compiled for the host and run by
// python sdk.py test --machine machines/weave: every frame valid, the weft's
// outline points distinct (the device merges repeated ones), the shuttle's run
// from the left post to rest, a fabric row per note, reduced motion, the pull
// arcs counting Timbre and the frame showing the model.
#include "../display.cpp"
#include "../tables.cpp"  // machine.json links it; host tests include their sources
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

// Every control at 0, 0.5 and 1, both models, at rest and mid-run.
void corners() {
    const double steps[] = {0.0, 0.5, 1.0};
    bool valid = true, separate = true;
    for (int model = 0; model < 2; ++model)
        for (double h : steps) for (double t : steps) for (double m : steps) for (double aux : steps) {
            Screen screen(model ? 0.75 : 0.0, h, t, m, aux);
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
    Screen va(0.0, 0.5, 0.5, 0.5, 0.0), wshp(0.75, 0.5, 0.5, 0.5, 0.0);
    va.frames(1);
    wshp.frames(1);
    check(!hidden(va.frame, weave::kBeamFlat) && hidden(va.frame, weave::kBeamArch), "va does not show the flat beam");
    check(hidden(wshp.frame, weave::kBeamFlat) && !hidden(wshp.frame, weave::kBeamArch), "wshp does not show the arch");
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
