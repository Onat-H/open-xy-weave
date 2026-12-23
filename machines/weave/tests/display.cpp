// The screen's own checks, compiled for the host and run by
// python sdk.py test --machine machines/weave: every frame valid, the wave's
// outline points distinct (the device merges repeated ones), the wave flat at
// rest and raised by a note, held while the note is and falling after it, the
// drums dying away by Morph, what Aux lets you hear, reduced motion, a track
// change that is no note, the wave following a playing voice's level, and the
// warp counting Harmonic.
#include "../display.cpp"
#include "../core.cpp"    // machine.json links them; host tests include their sources
#include "../tables.cpp"
#include "../engine.cpp"  // voices playing beside the screen, as on the device
#include <cstdio>
#include <cstring>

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

// How far the wave swings from its centre, pixels: its halves are drawn at scale 2.
int swing(const weave::Frame& frame) {
    int most = 0;
    for (unsigned p = 0; p < 2; ++p)
        for (unsigned i = 0; i < weave::Frame::point_count; ++i) {
            const int y = frame.paths[p].points[i].y;
            most = y > most ? y : -y > most ? -y : most;
        }
    return 2 * most / opxy::draw::unit;
}

// The brightest thread's shade, 0 (dark) to 7 (lit).
unsigned lit(const weave::Frame& frame) {
    unsigned most = 0;
    for (unsigned k = 0; k < weave::kWarpCount; ++k)
        if (!hidden(frame, weave::kWarp + k)) {
            const unsigned shade = frame.nodes[weave::kWarp + k].shade - weave::kThreadDark;
            most = shade > most ? shade : most;
        }
    return most;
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
        for (unsigned i = 0; i < count; ++i) weave::display(state, opxy::SynthScreenInput{input, false, {}, {}, {}}, frame);
    }
    // About a second of frames.
    void second() { frames(60); }
    void press() {
        ++input.note_serial;
        input.held_notes = 1;
        frames(1);
    }
    void release() {
        input.held_notes = 0;
        ++input.note_off_serial;
        frames(1);
    }
};

// Every control at 0, 0.5 and 1, every model, at rest and while a note sounds.
void corners() {
    const double steps[] = {0.0, 0.5, 1.0};
    bool valid = true, separate = true;
    for (int model = 0; model < weave::kModels; ++model)
        for (double h : steps) for (double t : steps) for (double m : steps) for (double aux : steps) {
            Screen screen(model_value(model), h, t, m, aux);
            screen.frames(2);
            valid = valid && opxy::draw::valid(screen.frame);
            separate = separate && distinct(screen.frame);
            screen.press();
            screen.frames(3);
            valid = valid && opxy::draw::valid(screen.frame);
            separate = separate && distinct(screen.frame);
        }
    check(valid, "an invalid frame at a control corner");
    check(separate, "a wave outline repeats a point");
}

void motion() {
    // At rest the wave lies flat and grey, the threads dark, from the page's first frame.
    Screen va(0.0, 0.5, 0.5, 0.5, 0.0);
    va.frames(1);
    check(swing(va.frame) == 0 && va.frame.nodes[0].shade == weave::kWaveRest && lit(va.frame) == 0,
          "the wave does not rest flat without a note");
    // A note strikes it at once, it holds while the note does, and falls after.
    va.press();
    check(swing(va.frame) > 40 && va.frame.nodes[0].shade == weave::kWaveStruck, "a note does not strike the wave");
    check(lit(va.frame) >= 5, "a note does not light the threads");
    va.second();
    check(swing(va.frame) > 40 && va.frame.nodes[0].shade == weave::kWaveSounding, "a held note does not hold the wave");
    va.release();
    va.second();
    check(swing(va.frame) == 0, "the wave does not fall within a second of the release");

    // The drums die away as Morph lets them, held or not.
    Screen short_kick(model_value(weave::kBassDrum), 0.5, 0.5, 0.0, 0.0), long_kick(model_value(weave::kBassDrum), 0.5, 0.5, 1.0, 0.0);
    short_kick.second();
    short_kick.second();
    long_kick.second();
    long_kick.second();
    short_kick.press();
    long_kick.press();
    short_kick.frames(30);
    long_kick.frames(30);
    check(swing(short_kick.frame) == 0, "a short kick still shows after 0.5 s");
    check(swing(long_kick.frame) > 10, "a long kick does not ring on");

    // Aux 100 on the string is its burst alone: flat once the burst has passed.
    Screen burst(model_value(weave::kString), 0.5, 0.5, 0.5, 1.0), string(model_value(weave::kString), 0.5, 0.5, 0.5, 0.0);
    burst.second();
    burst.second();
    string.second();
    string.second();
    burst.press();
    string.press();
    check(swing(burst.frame) > 10, "the string's burst does not show on AUX");
    burst.frames(20);
    string.frames(20);
    check(swing(burst.frame) == 0 && burst.frame.nodes[0].shade == weave::kWaveRest, "the string's AUX shows after its burst");
    check(swing(string.frame) > 10, "the string's OUT does not ring");

    // Reduced motion jumps: no opening, no accent, flat at the release.
    Screen still(0.0, 0.5, 0.5, 0.5, 0.0);
    still.input.reduced_motion = 1;
    still.frames(1);
    check(swing(still.frame) == 0, "reduced motion opens with the wave");
    still.press();
    const int held = swing(still.frame);
    check(held > 40 && still.frame.nodes[0].shade == weave::kWaveSounding, "reduced motion strikes the wave");
    still.frames(10);
    check(swing(still.frame) == held, "reduced motion moves a held wave");
    still.release();
    check(swing(still.frame) == 0, "reduced motion does not show the release at once");

    // A track change is no note.
    Screen other_track(0.0, 0.5, 0.5, 0.5, 0.0);
    other_track.second();
    other_track.second();
    other_track.input.track = 2;
    other_track.input.note_serial = 5;
    other_track.frames(1);
    check(other_track.frame.nodes[0].shade != weave::kWaveStruck, "a track change counts as a note");

    // Without sound the wave stays flat, whatever a control does, the model too.
    Screen turn(0.0, 0.5, 0.5, 0.5, 0.0);
    turn.frames(2);
    bool flat = true;
    for (int step = 0; step < 20; ++step) {
        turn.input.slots[2] = q31(step / 20.0);
        turn.frames(1);
        flat = flat && swing(turn.frame) == 0 && lit(turn.frame) == 0;
    }
    turn.input.slots[0] = q31(model_value(weave::kChord));
    turn.frames(1);
    flat = flat && swing(turn.frame) == 0;
    check(flat, "a turned control or a new model shows the wave without sound");
    // While a note sounds, a turned control reaches the wave at once.
    Screen sounding(0.0, 0.5, 0.0, 0.5, 0.0);
    sounding.frames(2);
    sounding.press();
    sounding.frames(30);
    const opxy::i32 before = sounding.frame.paths[0].points[8].y;
    sounding.input.slots[2] = q31(1.0);
    sounding.frames(1);
    check(sounding.frame.paths[0].points[8].y != before, "a turned control does not reach a sounding wave");
}

weave::Voice played;
weave::Shared played_shared;

// Frames with a voice rendering between them, about 12 blocks each, as on the
// device, where the voices' level reaches the screen.
void playing(Screen& screen, unsigned frames, bool rendering = true) {
    opxy::u32 pitch[64];
    for (opxy::u32& p : pitch) p = weave::kA0 * 5;
    for (unsigned f = 0; f < frames; ++f) {
        opxy::i32 out[64];
        if (rendering)
            for (unsigned block = 0; block < 12; ++block) weave::render(played, played_shared, 1, out, screen.input.slots, pitch);
        screen.frames(1);
    }
}

void strike(Screen& screen) {
    weave::initialize(played, played_shared, 1);
    screen.second();
    screen.second();
    weave::start(played, played_shared, 1);
    screen.press();
}

void metered() {
    // A held sound keeps the wave up, and it falls once the voice stops.
    Screen va(0.0, 0.5, 0.5, 0.5, 0.0);
    strike(va);
    check(swing(va.frame) > 40 && va.frame.nodes[0].shade == weave::kWaveStruck, "a note does not strike a metered wave");
    playing(va, 60);
    check(swing(va.frame) > 30, "a metered wave does not hold with the voice");
    playing(va, 20, false);
    check(swing(va.frame) == 0, "a metered wave outlives its voice");

    // A sound that dies away takes the wave with it, though the key stays held.
    Screen fast(model_value(weave::kSixOpB), 0.5, 0.5, 0.0, 0.0);
    strike(fast);
    playing(fast, 40);
    check(swing(fast.frame) == 0 && fast.state.level == 1 << 20, "a held note's wave outlives its sound");

    // The string at Aux 100: nothing but its burst reaches the output.
    Screen burst(model_value(weave::kString), 0.5, 0.5, 0.5, 1.0);
    strike(burst);
    playing(burst, 30);
    check(swing(burst.frame) == 0 && burst.frame.nodes[0].shade == weave::kWaveRest, "the string's AUX shows after its burst");

    // A released note falls even while its voice still renders (stock's envelope).
    Screen released(0.0, 0.5, 0.5, 0.5, 0.0);
    strike(released);
    playing(released, 10);
    released.release();
    playing(released, 90);
    check(swing(released.frame) == 0, "a released metered wave does not fall");

    // No note on this track: another track's voices do not raise the wave.
    Screen other(0.0, 0.5, 0.5, 0.5, 0.0);
    weave::initialize(played, played_shared, 1);
    other.second();
    other.second();
    weave::start(played, played_shared, 1);
    playing(other, 30);
    check(swing(other.frame) == 0, "voices without a note on this track raise the wave");
}

void controls() {
    // The model's name stays at 13 px on either page, in the row it belongs to.
    Screen page_one(model_value(weave::kStringMachine), 0.5, 0.5, 0.5, 0.0);
    page_one.frames(1);
    check(std::strcmp(page_one.frame.texts[weave::kModelName].chars, "strmach") == 0 && page_one.frame.texts[weave::kEditedValue].chars[0] == 0 &&
          page_one.frame.texts[weave::kModelName].scale == opxy::draw::unit, "the edited row's model name is not in its own 13 px slot");
    Screen page_two(model_value(weave::kStringMachine), 0.5, 0.5, 0.5, 0.0);
    page_two.input.shown[0] = 4;
    page_two.frames(1);
    check(page_two.frame.texts[weave::kModelName].chars[0] == 0 && std::strcmp(page_two.frame.texts[weave::kOtherValue].chars, "strmach") == 0 &&
          page_two.frame.texts[weave::kOtherValue].scale == opxy::draw::unit, "the other row's model name is not at 13 px");
    page_one.input.shown[0] = 4;  // moving to page 2, the name never grows
    bool steady = true;
    for (int f = 0; f < 15; ++f) {
        page_one.frames(1);
        steady = steady && (page_one.frame.texts[weave::kModelName].chars[0] ? page_one.frame.texts[weave::kModelName].scale
                                                                              : page_one.frame.texts[weave::kOtherValue].scale) == opxy::draw::unit;
    }
    check(steady, "the model's name changes size as the page changes");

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
}
}

int main() {
    corners();
    motion();
    metered();
    controls();
    if (!failures) std::puts("PASS weave display checks");
    return failures ? 1 : 0;
}
