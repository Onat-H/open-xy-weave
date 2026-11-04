// The loom (tools/panel.py draws it). Each element carries the grey of the
// header column whose control moves it: the frame's top beam is the model, the warp
// Harmonic, the shuttle Timbre and the weft Morph. The weft is the sound: the
// selected model's own engine, rendered here at a display frequency whenever
// a control changes, OUT as a thread and AUX as beads. A note sends the
// shuttle across, weaving the wave in behind it, and adds a row of fabric.
#include "display.h"
#include "core.h"

namespace weave {
// Node numbers, as tools/panel.py lays out the artwork.
const u32 kBar = 2, kBeamFlat = 10, kBeamArch = 11, kClothBeam = 12, kPosts = 13, kBeamDouble = 107, kBeamComb = 109,
          kBeamBars = 110, kBeamSteps = 111, kBeamLater = 112;
const u32 kWarp = 15, kWarpCount = 34, kFabric = 49, kFabricRows = 7, kBeads = 56, kBeadCount = 32;
const u32 kOver = 88, kOverCount = 8, kShuttle = 96, kShuttleParts = 8, kArcs = 104, kArcCount = 3;
// Palette entries: the weft heard and not heard, as a thread and as beads.
const u32 kHeard = 0, kQuiet = 1, kBeadHeard = 2, kBeadQuiet = 3;

namespace {
namespace draw = opxy::draw;

// A model's beam: one node, or fm's two rails; from chord on, one node each in model order.
u32 beam_of(u32 model, u32 part) {
    static const u32 first[6][2] = {{kBeamFlat, kBeamFlat}, {kBeamArch, kBeamArch}, {kBeamDouble, kBeamDouble + 1},
                                    {kBeamComb, kBeamComb}, {kBeamBars, kBeamBars}, {kBeamSteps, kBeamSteps}};
    return model < 6 ? first[model][part] : kBeamLater + model - 6;
}

// Geometry in pixels. The weft spans 63 samples from kLeft to kRight.
const i32 kLeft = 40, kRight = 360, kCentre = 112, kShuttleStart = 2, kShuttleRest = 398, kTail = 38;
const i32 kStep = (kRight - kLeft) * draw::unit / 62;
const u32 kThreadPoints = 63;
const i32 kSettle = 154;  // the shuttle's run, Q10 seconds (0.15 s)

// The waves: 1/64 cycle per sample, shaped as for a low note (55 Hz), so
// the waveshaper's taming of high notes does not flatten the picture.
const u32 kDisplayFrequency = 67108864u;
const u32 kTameFrequency = 5356535u;

opxy::i16 q13(i32 q29) {
    const i32 v = q29 >> 16;
    return static_cast<opxy::i16>(clamp(v, -16384, 16383));
}

// The engine the screen renders with: one for every display, as the screen
// draws one track at a time. Static, as the large engines' delay lines would
// not belong on the GUI's stack; zero-initialized, it needs no constructor.
Engines display_engine;
LargeEngines display_large;

// One settling block, then two cycles at every other sample.
void render_waves(DisplayState& state, u32 model, const Controls& controls) {
    Engines& engine = display_engine;
    engine.large = &display_large;
    engine_init(engine, model);
    i32 out[kChunk], aux[kChunk];
    u32 n = 0;
    for (u32 block = 0; block < 3; ++block) {
        Controls c = controls;
        c.trigger = block == 0 ? kTriggerRisingEdge | kTriggerHigh : kTriggerHigh;
        engine_prepare(engine, model, c, kTameFrequency);
        for (u32 chunk = 0; chunk < kChunks; ++chunk) {
            engine_render(engine, model, chunk, kDisplayFrequency, out, aux, true, true);
            if (block == 0) continue;
            for (u32 i = 0; i < kChunk; i += 2, ++n) {
                state.out[n] = q13(out[i]);
                state.aux[n] = q13(aux[i]);
            }
        }
    }
}

// A Q13 sample's height on the loom, Q10 pixels: 34 px for full scale.
i32 height(i32 sample) { return clamp(kCentre * draw::unit - ((sample * 17) >> 2), 56 * draw::unit, 168 * draw::unit); }

i32 sample_x(u32 i) { return kLeft * draw::unit + static_cast<i32>(i) * kStep; }

// Half of the weft as a thin closed ribbon about its origin, drawn at scale 2.
void ribbon(Frame::path_type& path, const i32* ys, u32 first, i32 origin, u32 key) {
    if (path.key == key) return;
    const i32 offset = 307;  // 0.3 px either side of the wave
    for (u32 j = 0; j < 32; ++j) {
        const i32 x = (sample_x(first + j) - origin * draw::unit) / 2;
        const i32 y = (ys[first + j] - kCentre * draw::unit) / 2;
        path.points[j].x = x;
        path.points[j].y = y - offset;
        path.points[63 - j].x = x;
        path.points[63 - j].y = y + offset;
    }
    path.key = key;
}

// Harmonic moves the warp. va and grain double each thread as their two
// oscillators part (detune, formant ratio); wshp spaces the threads by the
// selected waveshaper's curve; fm shows four threads per harmonic of its
// modulator's ratio; add gathers them into bumps, one more for each eighth
// of 16 harmonics^2; wtbl shows eight threads per bank it reads and pairs
// them where the banks step instead of blending. Fills xs (Q10) and returns
// how many threads show.
u32 warp(u32 model, i32 harmonics, i32* xs) {
    if (model == kWaveshaping) {
        const i32 shape = mul(harmonics, 2147429960);  // * 3.9999 / 4, as the engine selects
        const u32 table = static_cast<u32>(shape >> 29), shape_weight = static_cast<u32>(shape >> 13) & 0xffffu;
        for (u32 k = 0; k < kWarpCount; ++k) {
            const u32 position = static_cast<u32>(minimum(static_cast<i32>(k * (256u << 16) / (kWarpCount - 1)), (256 << 16) - 1));
            const i32 a = lerp15(kWaveshapers[table], position >> 16, position & 0xffffu);
            const i32 b = lerp15(kWaveshapers[table + 1], position >> 16, position & 0xffffu);
            const i32 curve = a + mul(b - a, static_cast<i32>(shape_weight << 15));  // Q30, -1..1
            xs[k] = 240 * draw::unit + (curve >> 20) * 205;
        }
        return kWarpCount;
    }
    if (model == kFm) {
        // The engine's quantized ratio, as a multiple of the note in Q24.
        const u32 h = static_cast<u32>(harmonics), index = h >> 24;
        const i32 a = kFmRatio[index], b = kFmRatio[index + 1];
        const u32 multiple = transpose(1u << 24, transposition(a + mul(b - a, static_cast<i32>(((h >> 8) & 0xffffu) << 15))), 1u << 30);
        const u32 count = static_cast<u32>(clamp(static_cast<i32>((4 * multiple + (1u << 23)) >> 24), 2, kWarpCount));
        for (u32 k = 0; k < count; ++k) xs[k] = (40 + static_cast<i32>(400 * k / (count - 1))) * draw::unit;
        return count;
    }
    if (model == kAdditive) {
        const i32 bumps = mul(harmonics, harmonics);  // as the engine's 16 harmonics^2, over 16
        const u32 clusters = 1 + static_cast<u32>(bumps >> 28);  // 1..8
        const i32 pull = mul(harmonics, 1503238554);  // 0.7 harmonics
        for (u32 k = 0; k < kWarpCount; ++k) {
            const i32 even = 40 * draw::unit + static_cast<i32>(400 * draw::unit * k / (kWarpCount - 1));
            const u32 j = k * clusters / kWarpCount;
            const i32 centre = 40 * draw::unit + static_cast<i32>(400 * draw::unit * (2 * j + 1) / (2 * clusters));
            xs[k] = even + mul(centre - even, pull);
        }
        return kWarpCount;
    }
    if (model == kWavetable) {
        const u32 z = static_cast<u32>(mul(harmonics, 1879021348) >> 28);  // 0..6, as the engine's 6.9999 harmonics
        const u32 bank = z >= 4 ? 7 - z : z, count = 8 * (bank + 1);
        const i32 gap = z >= 4 ? 3 * draw::unit : 0;  // stepping banks pair their threads
        for (u32 k = 0; k < count; ++k)
            xs[k] = 40 * draw::unit + static_cast<i32>(400 * draw::unit * (k / 2 * 2 + 1) / count) + (k & 1 ? gap : -gap) / 2;
        return count;
    }
    const i32 gap = (absolute(harmonics - kOne30) >> 20) * 5;  // 0..5 px, Q10
    for (u32 k = 0; k < kWarpCount; ++k)
        xs[k] = (40 + 25 * static_cast<i32>(k / 2)) * draw::unit + (k & 1 ? gap / 2 : -gap / 2);
    return kWarpCount;
}
}  // namespace

inline void display_reset(DisplayState& state) {
    state.header.reset();
    state.initialized = 0;
}

inline void display(DisplayState& state, const opxy::draw::Input& input, Frame& frame) {
    const char* const titles[8] = {"Model", "Harmonic", "Timbre", "Morph", "Aux", "Eco", "", ""};
    char values[8][draw::header_capacity];
    for (u32 i = 0; i < 8; ++i) draw::header_amount(values[i], draw::header_capacity, input.slots[i]);
    const u32 model = model_from(input.slots[0]);
    const char* const models[kModels] = {"va", "wshp", "fm", "grain", "add", "wtbl", "chord", "speech",
                                         "swarm", "noise", "dust", "string", "modal", "kick", "snare", "hihat",
                                         "vcf", "pd", "6op 1", "6op 2", "6op 3", "terrain", "strmach", "chip"};
    draw::copy(values[0], draw::header_capacity, models[model]);
    draw::copy(values[5], draw::header_capacity, unipolar(input.slots[5]) >= kOne30 ? "on" : "off");
    const opxy::u8 slots[2][4] = {{0, 1, 2, 3}, {4, 5, 2, 3}};
    draw::page_header(state.header, input, frame, titles, values, kBar, slots);

    const Controls controls = {unipolar(input.slots[1]), unipolar(input.slots[2]), unipolar(input.slots[3]),
                               kTriggerHigh, kAccent};
    const i32 aux_mix = unipolar(input.slots[4]);
    const bool fresh = !state.initialized || state.track != input.track;
    const i32 key[4] = {static_cast<i32>(model), controls.harmonics, controls.timbre, controls.morph};
    if (fresh || key[0] != state.key[0] || key[1] != state.key[1] || key[2] != state.key[2] || key[3] != state.key[3]) {
        render_waves(state, model, controls);
        for (u32 i = 0; i < 4; ++i) state.key[i] = key[i];
        ++state.version;
    }

    // A note sends the shuttle across and weaves another row of fabric.
    if (fresh) {
        state.note_serial = input.note_serial;
        state.flight = 0;
        state.fabric = 0;
    }
    const bool note = !fresh && input.track < 8 && input.note_serial != state.note_serial;
    if (note) {
        // The run starts at the left post on this frame and moves from the next.
        state.note_serial = input.note_serial;
        state.flight = draw::unit;
        state.flight_time = 0;
        state.fabric = (state.fabric + 1) % kFabricRows;
    }
    if (input.reduced_motion) {
        state.flight = 0;
    } else if (state.flight > 0 && !note) {
        const i32 dt = draw::clamp(input.elapsed, 0, kSettle);
        state.flight_time += dt;
        state.flight = state.flight_time >= kSettle ? 0
            : draw::floor_q10(state.flight * static_cast<i32>(draw::page_header_detail::remaining(static_cast<u32>(dt)) >> 6));
    }
    state.initialized = 1;
    state.track = input.track;

    // The weft, woven up to the shuttle's tail and still flat beyond it.
    const i32 shuttle_x = kShuttleStart * draw::unit + (kShuttleRest - kShuttleStart) * (draw::unit - state.flight);
    const i32 tail = shuttle_x - kTail * draw::unit;
    i32 ys[kThreadPoints];
    u32 woven = 0;
    for (u32 i = 0; i < kThreadPoints; ++i) {
        const bool in = sample_x(i) <= tail;
        ys[i] = in ? height(state.out[i]) : kCentre * draw::unit;
        woven += in;
    }
    const u32 path_key = 1 + ((state.version & 0xffffffu) << 7) + woven;
    ribbon(frame.paths[0], ys, 0, 120, path_key);
    ribbon(frame.paths[1], ys, 31, 280, path_key);
    const u32 out_shade = aux_mix < 1431655765 ? kHeard : kQuiet;  // OUT heard below two thirds of Aux
    draw::place(frame, 0, 120 * draw::unit, kCentre * draw::unit, 2 * draw::unit, out_shade, draw::stroke);
    draw::place(frame, 1, 280 * draw::unit, kCentre * draw::unit, 2 * draw::unit, out_shade, draw::stroke);
    const u32 bead_shade = aux_mix > 715827883 ? kBeadHeard : kBeadQuiet;  // AUX heard above a third
    for (u32 j = 0; j < kBeadCount; ++j) {
        const u32 i = 2 * j;
        const i32 y = sample_x(i) <= tail ? height(state.aux[i]) : kCentre * draw::unit;
        draw::place(frame, kBeads + j, sample_x(i), y, draw::unit, bead_shade, draw::fill_and_stroke);
    }

    // The frame shows the model by its top beam; the warp, Harmonic.
    for (u32 other = 0; other < kModels; ++other)
        if (other != model) {
            draw::hide(frame, beam_of(other, 0));
            draw::hide(frame, beam_of(other, 1));
        }
    draw::place(frame, beam_of(model, 0), 20 * draw::unit, 44 * draw::unit, draw::unit, 0, draw::keep);
    draw::place(frame, beam_of(model, 1), 20 * draw::unit, model == kFm ? 49 * draw::unit + 410 : 44 * draw::unit,
                draw::unit, 0, draw::keep);
    draw::place(frame, kClothBeam, 20 * draw::unit, 178 * draw::unit, draw::unit, 0, draw::keep);
    draw::place(frame, kPosts, 20 * draw::unit, 48 * draw::unit, draw::unit, 0, draw::keep);
    draw::place(frame, kPosts + 1, 455 * draw::unit, 48 * draw::unit, draw::unit, 0, draw::keep);
    i32 warp_xs[kWarpCount];
    const u32 threads = warp(model, controls.harmonics, warp_xs);
    for (u32 k = 0; k < kWarpCount; ++k) {
        if (k < threads) draw::place(frame, kWarp + k, warp_xs[k], 50 * draw::unit, draw::unit, 0, draw::keep);
        else draw::hide(frame, kWarp + k);
    }
    // Every fourth warp thread passes over the weft where it is woven.
    for (u32 m = 0; m < kOverCount; ++m) {
        const u32 k = 2 + 4 * m;
        const i32 x = k < threads ? warp_xs[k] : -draw::unit;
        if (x < kLeft * draw::unit || x > kRight * draw::unit || x > tail) {
            draw::hide(frame, kOver + m);
            continue;
        }
        const u32 i = static_cast<u32>((x - kLeft * draw::unit + kStep / 2) / kStep);
        draw::place(frame, kOver + m, x, ys[i < kThreadPoints ? i : kThreadPoints - 1], draw::unit, 0, draw::keep);
    }
    for (u32 k = 0; k < kFabricRows; ++k) {
        const i32 row = static_cast<i32>((k + state.fabric) % kFabricRows);
        draw::place(frame, kFabric + k, 25 * draw::unit, (189 + 4 * row) * draw::unit, draw::unit, 0, draw::keep);
    }

    // The shuttle rides the weft at its tail, its pull arcs counting Timbre.
    i32 shuttle_y = kCentre * draw::unit;
    if (tail >= kLeft * draw::unit) {
        const u32 i = static_cast<u32>((tail - kLeft * draw::unit) / kStep);
        shuttle_y = draw::clamp(ys[i < kThreadPoints ? i : kThreadPoints - 1], 80 * draw::unit, 144 * draw::unit);
    }
    for (u32 p = 0; p < kShuttleParts; ++p)
        draw::place(frame, kShuttle + p, shuttle_x, shuttle_y, draw::unit, 0, draw::keep);
    const u32 arcs = controls.timbre < 214748365 ? 0 : controls.timbre < 858993459 ? 1 : controls.timbre < 1610612736 ? 2 : 3;
    for (u32 a = 0; a < kArcCount; ++a) {
        if (a < arcs) draw::place(frame, kArcs + a, shuttle_x, shuttle_y, draw::unit, 0, draw::keep);
        else draw::hide(frame, kArcs + a);
    }
}
}
