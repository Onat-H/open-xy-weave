// The screen: one wave across the warp. The wave is the sound: the selected
// model's own engine, run here at a display frequency, OUT and AUX mixed as
// Aux mixes them, so it lies flat where nothing is heard. A note raises it,
// with an accent easing out over 0.15 s; it holds while the note does and
// falls once the note is released, and the drums, the string and modal die
// away as their Morph lets them. While it sounds, the engine runs on: noise
// flickers, grains, chords and envelopes move, and a steady wave drifts
// slowly along. Without sound it stays flat, whatever a control does. Harmonic
// spaces the warp's threads, and each lights where the wave swings past it.
#include "display.h"
#include "core.h"
#include "output.h"

namespace weave {
// Node numbers, as tools/panel.py lays out the artwork.
const u32 kBar = 2, kWarp = 10, kWarpCount = 34;
// Text slots, as tools/panel.py lays them out: the header's value on the edited
// row and on the other row in the first column, and the model's name.
const u32 kEditedValue = 4, kOtherValue = 12, kModelName = 16;
// Palette entries: the wave at rest, quiet, sounding and struck, then the
// warp's threads from dark to lit.
const u32 kWaveRest = 0, kWaveQuiet = 1, kWaveSounding = 2, kWaveStruck = 3, kThreadDark = 4, kThreadShades = 8;

namespace {
namespace draw = opxy::draw;

// Geometry in pixels. The wave spans 63 samples from kLeft to kRight about
// kCentre, at most kReach either way; its halves are drawn at scale 2 about
// their origins.
const i32 kLeft = 40, kRight = 440, kCentre = 129, kReach = 82, kTop = 44;
const i32 kStep = (kRight - kLeft) * draw::unit / 62;
const u32 kPoints = 63;
const i32 kOrigins[2] = {140, 340};

// The waves: 1/64 cycle per sample, shaped as for a low note (55 Hz), so the
// waveshaper's taming of high notes does not flatten the picture. The
// frequency is 1/128 high, so a steady wave drifts along as the engine runs
// on, about half a cycle a second.
const u32 kDisplayFrequency = 67108864u + (67108864u >> 7);
const u32 kTameFrequency = 5356535u;

// Times, Q10 seconds: a window's interval while the engine runs, the accent's ease.
const i32 kWindow = 34, kSettle = 154;
// Levels, Q20: a note's, and below which the wave rests.
const i32 kFull = 1 << 20, kRest = 1 << 12;
// A released note's fall, Q16 per second, as -30 dB in 3.45 / rate seconds.
const i32 kRelease = 753664;
// A wave whose peak is below this rests flat: about -72 dB, Q13.
const i32 kFloor = 2;
// With the voices' level: its fall between peaks (-30 dB in 0.1 s), a released
// note's fall (-30 dB in 0.6 s; the sound ends sooner if stock stops the voice),
// and full scale's Q31 peak as a Q20 level (outputPeakQ31 / 2^20).
const i32 kMeterFall = 2260992, kMeteredRelease = 376832, kPeakUnit = 466;
// How long a silent window waits before the engine is struck again, Q10 s.
const i32 kStrikeAgain = 1536;

opxy::i16 q13(i32 q29) {
    const i32 v = q29 >> 16;
    return static_cast<opxy::i16>(clamp(v, -16384, 16383));
}

u32 root(u32 x) {  // floor(sqrt(x))
    u32 r = 0, bit = 1u << 30;
    while (bit > x) bit >>= 2;
    while (bit) {
        if (x >= r + bit) {
            x -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}

// The engine the screen renders with: one for every display, as the screen
// draws one track at a time. Static, as the large engines' delay lines would
// not belong on the GUI's stack; zero-initialized, it needs no constructor.
Engines display_engine;
LargeEngines display_large;
Limiter display_limiters[2];

// A window of the wave: two cycles at every other sample, OUT and AUX after
// Plaits' gains, mixed as Aux mixes them. A restart starts the engine afresh,
// struck by a note or, woken by a control, settled for a block first.
void window(DisplayState& state, u32 model, const Controls& controls, i32 aux_mix, bool restart, bool struck, bool metered) {
    Engines& engine = display_engine;
    engine.large = &display_large;
    if (restart) {
        engine_init(engine, model);
        display_limiters[0].init();
        display_limiters[1].init();
    }
    const bool want_out = aux_mix < kOne31, want_aux = aux_mix > 0;
    const u32 settle = restart && !struck ? 1 : 0;
    i32 peak = 0;
    u32 n = 0;
    for (u32 block = 0; block < settle + 2; ++block) {
        Controls c = controls;
        c.trigger = restart && block == 0 ? kTriggerRisingEdge | kTriggerHigh : kTriggerHigh;
        engine_prepare(engine, model, c, kTameFrequency);
        for (u32 chunk = 0; chunk < kChunks; ++chunk) {
            i32 out[kChunk], aux[kChunk], o[kChunk], a[kChunk];
            engine_render(engine, model, chunk, kDisplayFrequency, out, aux, want_out, want_aux);
            if (want_out) post<kChunk>(display_limiters[0], out, kOutGain[model], o);
            if (want_aux) post<kChunk>(display_limiters[1], aux, kAuxGain[model], a);
            if (block < settle) continue;
            for (u32 i = 0; i < kChunk; i += 2, ++n) {
                const i32 heard = !want_aux ? o[i] : !want_out ? a[i] : o[i] + mul(a[i] - o[i], aux_mix);
                state.wave[n] = q13(heard);
                peak = maximum(peak, absolute(static_cast<i32>(state.wave[n])));
            }
        }
    }
    // The recent peak: at once on a restart or a louder window, else falling.
    // It sets the wave's height at about 8 dB a second; with the voices' level
    // setting the height it only scales the shape, at about 75 dB a second.
    state.peak = restart ? peak : maximum(peak, state.peak - (state.peak >> (metered ? 2 : 5)));
    ++state.version;
    state.live = 1;
}

// A peak's height on the screen, Q10 pixels: 78 px for Plaits' usual 0.6 of
// full scale, by the square root of the level, so quiet models still show
// their shape but smaller.
i32 peak_height(i32 peak) {
    const u32 ratio = static_cast<u32>(minimum(peak, 8192)) * 65536u / 4915u;  // peak / 0.6, Q16
    return minimum(static_cast<i32>((78u * static_cast<u32>(draw::unit) * root(ratio)) >> 8), kReach * draw::unit);
}

// How fast a model's own sound dies away, Q16 per second (see kRelease); 0
// for those that sound while the note is held. As measured on the voice at
// note 60, the drums and modal reach -30 dB at Morph 0 in kick 44 ms, snare
// 48 ms, hihat 28 ms and modal 45 ms, and 6.3, 6.2, 6.7 and 7.5 octaves
// longer at Morph 1: the screen's engine, a window every 33 ms, plays them
// about 11 times too slowly to show it. The string's engine dies away on the
// screen about as fast as it sounds, so it needs none.
i32 decay_rate(u32 model, i32 morph) {
    u32 rate, slope;  // Q16 per second at Morph 0; octaves at Morph 1, Q8
    switch (model) {
        case kBassDrum: rate = 5138022u; slope = 1613u; break;
        case kSnareDrum: rate = 4710400u; slope = 1587u; break;
        case kHiHat: rate = 8075264u; slope = 1708u; break;
        case kModal: rate = 5024427u; slope = 1920u; break;
        default: return 0;
    }
    const u32 octaves = (slope * (static_cast<u32>(morph) >> 15)) >> 8;  // Q16
    rate >>= octaves >> 16;
    const u32 fraction = octaves & 0xffffu;  // between octaves, linearly
    return static_cast<i32>(rate - ((((rate >> 1) >> 6) * (fraction >> 6)) >> 4));
}

// A level (Q20) after dt (Q10 s) of falling at rate (Q16 per second).
i32 fall(i32 level, i32 rate, i32 dt) {
    if (rate <= 0 || dt <= 0 || level <= 0) return level;
    const i32 x = ((rate >> 6) * dt) >> 10;  // rate * dt, Q10
    const i32 next = (level * ((draw::unit << 10) / (draw::unit + x))) >> 10;
    return next < 64 ? 0 : next;
}

i32 sample_x(u32 i) { return kLeft * draw::unit + static_cast<i32>(i) * kStep; }

// Half of the wave as a thin closed ribbon about its origin, drawn at scale 2.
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
    state.notes.reset();
    state.initialized = 0;
}

inline void display(DisplayState& state, const opxy::SynthScreenInput& input, Frame& frame) {
    const char* const titles[8] = {"Model", "Harmonic", "Timbre", "Morph", "Aux", "Eco", "", ""};
    char values[8][draw::header_capacity];
    for (u32 i = 0; i < 8; ++i) draw::header_amount(values[i], draw::header_capacity, input.slots()[i]);
    const u32 model = model_from(input.slots()[0]);
    const char* const models[kModels] = {"va", "wshp", "fm", "grain", "add", "wtbl", "chord", "speech",
                                         "swarm", "noise", "dust", "string", "modal", "kick", "snare", "hihat",
                                         "vcf", "pd", "6op 1", "6op 2", "6op 3", "terrain", "strmach", "chip"};
    draw::copy(values[0], draw::header_capacity, models[model]);
    draw::copy(values[5], draw::header_capacity, unipolar(input.slots()[5]) >= kOne30 ? "on" : "off");
    const opxy::u8 slots[2][4] = {{0, 1, 2, 3}, {4, 5, 2, 3}};
    draw::page_header(state.header, input, frame, titles, values, kBar, slots);
    // Model names run to seven letters, too wide for the edited row's 20 px
    // value. They stay at the other row's 13 px on either page, in a slot of
    // their own authored at that size where the row is edited.
    const bool model_edited = state.header.position < draw::unit / 2;
    const draw::Text edited = frame.texts[kEditedValue];
    draw::text(frame, kModelName, edited.x, edited.y, draw::unit, model_edited ? values[0] : "");
    if (model_edited) draw::text(frame, kEditedValue, edited.x, edited.y, edited.scale, "");
    else frame.texts[kOtherValue].scale = draw::unit;

    const Controls controls = {unipolar(input.slots()[1]), unipolar(input.slots()[2]), unipolar(input.slots()[3]),
                               kTriggerHigh, kAccent};
    const i32 aux_mix = unipolar(input.slots()[4]);
    const bool fresh = !state.initialized || state.track != input.track().firmwareIndex();
    const bool still = input.reducedMotion() != 0;
    const i32 dt = fresh ? 0 : draw::clamp(input.elapsed(), 0, 205);  // at most 0.2 s a frame
    state.notes.update(input);

    // What changed: a note, a control, the model.
    const i32 key[5] = {static_cast<i32>(model), controls.harmonics, controls.timbre, controls.morph, aux_mix};
    bool turned = false;
    for (u32 i = 0; i < 5; ++i) turned = turned || key[i] != state.key[i];
    const bool other_model = key[0] != state.key[0];
    for (u32 i = 0; i < 5; ++i) state.key[i] = key[i];
    // The voices' level: only once their count moves, so never in the browser
    // preview, and not with reduced motion, whose wave jumps with the note.
    if (fresh || other_model) meter.peak[model] = 0;
    const u32 beat = meter.beat;
    if (fresh) state.metered = 0;
    else if (beat != state.beat) state.metered = 1;
    state.beat = beat;
    const bool metered = state.metered && !still;
    const i32 taken = meter.peak[model];
    meter.peak[model] = 0;
    state.loud = !metered || fresh ? 0 : maximum(taken / kPeakUnit, fall(state.loud, kMeterFall, dt));
    if (fresh) {
        state.level = state.hit = 0;
        state.hit_time = 1 << 20;
        state.live = 0;
        state.since = 0;
        state.note_serial = input.noteSerial();
    }
    const bool note = !fresh && input.track().firmwareIndex() < 8 && input.noteSerial() != state.note_serial;
    state.note_serial = input.noteSerial();
    if (note) {
        state.level = kFull;
        state.hit = still ? 0 : draw::unit;
        state.hit_time = 0;
    }

    // The level: full from a note, held while the note is, falling once it is
    // released. Without the voices' level it also falls as fast as the model's
    // own sound dies away, as far as that is known. Without note activity, a
    // note counts as held for 0.3 s.
    const bool held = input.heldNotes().valueOr(opxy::draw::notes_unavailable) <= 128 ? input.heldNotes().valueOr(opxy::draw::notes_unavailable) != 0 : state.hit_time < 307;
    if (!note) {
        state.hit_time = minimum(state.hit_time + dt, 1 << 20);
        if (still) {
            if (!held) state.level = 0;
            state.hit = 0;
        } else {
            const i32 own = metered ? 0 : decay_rate(model, controls.morph);
            state.level = fall(state.level, held ? own : maximum(own, metered ? kMeteredRelease : kRelease), dt);
            state.hit = state.hit_time >= kSettle ? 0
                : draw::floor_q10(state.hit * static_cast<i32>(draw::page_header_detail::remaining(static_cast<u32>(dt)) >> 6));
        }
    }

    // While the wave shows, the engine runs on, a window every 33 ms; with
    // reduced motion it renders only what a note or a turn changed.
    const i32 shown = metered ? minimum(state.level, state.loud) : state.level;
    if (shown < kRest) state.live = 0;
    state.since = minimum(state.since + dt, 1 << 20);
    // The screen's engine can fall silent, played at a higher note than the
    // voice's, while the voice still sounds: it is struck again.
    const bool lost = metered && state.live && shown >= kRest && state.peak < kFloor && state.hit_time >= kStrikeAgain;
    if (note || shown >= kRest) {
        const bool restart = note || lost || other_model || !state.live;
        if (restart || turned || (!still && state.since >= kWindow)) {
            window(state, model, controls, aux_mix, restart, note || lost, metered);
            state.since = 0;
            if (lost) state.hit_time = 0;
        }
    }
    // A note strikes at once, ahead of the voices' first block.
    if (note && metered) state.loud = maximum(state.loud, state.peak << 7);
    state.initialized = 1;
    state.track = input.track().firmwareIndex();

    // The wave: the window's shape at the height of what sounds, with the
    // accent on top.
    i32 height = 0;
    if (state.peak >= kFloor && (metered ? minimum(state.level, state.loud) : state.level) >= kRest) {
        const i32 heard = draw::floor_q10(peak_height(metered ? state.loud >> 7 : state.peak) * (state.level >> 10));
        height = draw::floor_q10(heard * (draw::unit + (state.hit >> 2)));
    }
    i32 ys[kPoints], swing = 0;
    for (u32 i = 0; i < kPoints; ++i) {
        const i32 y = height ? clamp(state.wave[i] * height / state.peak, -kReach * draw::unit, kReach * draw::unit) : 0;
        ys[i] = kCentre * draw::unit - y;
        swing = maximum(swing, absolute(y));
    }
    const u32 path_key = 1 + ((state.version & 0xfffffu) << 11) + static_cast<u32>(height >> 6);
    ribbon(frame.paths[0], ys, 0, kOrigins[0], path_key);
    ribbon(frame.paths[1], ys, 31, kOrigins[1], path_key);
    // Its shade follows how far it swings: a flat wave rests grey however loud the note.
    const u32 wave_shade = swing < 4 * draw::unit ? kWaveRest : state.hit > 409 ? kWaveStruck
                         : swing >= 24 * draw::unit ? kWaveSounding : kWaveQuiet;
    for (u32 half = 0; half < 2; ++half)
        draw::place(frame, half, kOrigins[half] * draw::unit, kCentre * draw::unit, 2 * draw::unit, wave_shade, draw::Paint::stroke);

    // The warp: Harmonic spaces the threads; each lights where the wave swings past it.
    i32 warp_xs[kWarpCount];
    const u32 threads = warp(model, controls.harmonics, warp_xs);
    const i32 accent = (state.hit * 3) >> 10;
    for (u32 k = 0; k < kWarpCount; ++k) {
        if (k >= threads) {
            draw::hide(frame, kWarp + k);
            continue;
        }
        const i32 i = clamp((warp_xs[k] - kLeft * draw::unit + kStep / 2) / kStep, 0, static_cast<i32>(kPoints) - 1);
        const i32 swing = absolute(ys[i] - kCentre * draw::unit);
        const i32 lit = minimum(swing * static_cast<i32>(kThreadShades) / (kReach * draw::unit) + accent,
                                static_cast<i32>(kThreadShades) - 1);
        draw::place(frame, kWarp + k, warp_xs[k], kTop * draw::unit, draw::unit, kThreadDark + static_cast<u32>(lit),
                    draw::Paint::fill_and_stroke);
    }
}
}
