#pragma once
// Plaits' ChiptuneEngine (plaits/dsp/engine2/chiptune_engine.cc) with its
// Arpeggiator (engine2/arpeggiator.h), the ChordBank it reads
// (plaits/dsp/chords/chord_bank.cc), stmlib's HysteresisQuantizer2, and the
// SuperSquareOscillator and NESTriangleOscillator of plaits/dsp/oscillator,
// in fixed point.
#include "engines.h"

namespace weave {
namespace chip {
// stmlib's HysteresisQuantizer2 (not symmetric, hysteresis 0.075) of a
// control already scaled by the number of steps, Q24.
struct Quantizer {
    i32 steps, value;

    void init(i32 n) {
        steps = n;
        value = 0;
    }
    i32 process(i32 scaled) {
        const i32 v = scaled - (1 << 23);                            // offset -0.5
        const i32 h = v > value * (1 << 24) ? -1258291 : 1258291;    // 0.075
        value = clamp((v + h + (1 << 23)) >> 24, 0, steps - 1);
        return value;
    }
};

// Plaits' chords (without JON_CHORDS), semitones Q16. Notes at 0.01, 7.01,
// 11.99 and 12 semitones double another and are not counted as notes.
const i32 kChords = 11, kChordNotes = 4;
const i32 kChordSemitones[kChords][kChordNotes] = {
    {0, 655, 785777, 786432},           // OCT
    {0, 458752, 459407, 786432},        // 5
    {0, 327680, 458752, 786432},        // sus4
    {0, 196608, 458752, 786432},        // m
    {0, 196608, 458752, 655360},        // m7
    {0, 196608, 655360, 917504},        // m9
    {0, 196608, 655360, 1114112},       // m11
    {0, 131072, 589824, 1048576},       // 69
    {0, 262144, 720896, 917504},        // M9
    {0, 262144, 458752, 720896},        // M7
    {0, 262144, 458752, 786432},        // M
};

// The ChordBank's chord selection and its sorted notes.
struct Chords {
    Quantizer index;
    i32 sorted[kChordNotes];  // semitones, folded into an octave (up to 12), ascending

    void init() {
        index.init(kChords);
        sort();  // ChordBank::Reset
    }
    void set_chord(i32 parameter) { index.process(mul(parameter, 188240360)); }  // parameter 1.02 * 11
    i32 num_notes() const {
        i32 count = 0;
        for (i32 j = 0; j < kChordNotes; ++j) {
            const i32 s = kChordSemitones[index.value][j];
            count += s != 655 && s != 459407 && s != 785777 && s != 786432;
        }
        return count;
    }
    // ChordBank::Sort: each ratio halved while above 2, then sorted.
    void sort() {
        for (i32 j = 0; j < kChordNotes; ++j) {
            i32 s = kChordSemitones[index.value][j];
            while (s > 12 * 65536) s -= 12 * 65536;
            i32 k = j;
            for (; k > 0 && sorted[k - 1] > s; --k) sorted[k] = sorted[k - 1];
            sorted[k] = s;
        }
    }
};

// Plaits' Arpeggiator: up, down, up and down, or random through the notes
// of a chord, over one, two or four octaves.
struct Arpeggiator {
    enum Mode { kUp, kDown, kUpDown, kRandom };
    i32 mode, range, note, octave, direction;

    void init() {
        mode = kUp;
        range = 1;  // Plaits sets it before every clock
        note = octave = 0;
        direction = 1;
    }
    void clock(i32 num_notes, Random& random) {
        if (num_notes == 1 && range == 1) {
            note = octave = 0;
            return;
        }
        if (mode == kRandom) {
            // Rare (a note's start): two 32-bit divisions.
            while (true) {
                const u32 w = random.word();
                const i32 o = static_cast<i32>((w >> 4) % static_cast<u32>(range));
                const i32 n = static_cast<i32>((w >> 20) % static_cast<u32>(num_notes));
                if (o != octave || n != note) {
                    octave = o;
                    note = n;
                    break;
                }
            }
            return;
        }
        if (mode == kUp) direction = 1;
        if (mode == kDown) direction = -1;
        note += direction;
        bool done = false;
        while (!done) {
            done = true;
            if (note >= num_notes || note < 0) {
                octave += direction;
                note = direction > 0 ? 0 : num_notes - 1;
            }
            if (octave >= range || octave < 0) {
                octave = direction > 0 ? 0 : range - 1;
                if (mode == kUpDown) {
                    direction = -direction;
                    note = direction > 0 ? 1 : num_notes - 2;
                    octave = direction > 0 ? 0 : range - 1;
                    done = false;
                }
            }
        }
    }
};

// Plaits' SuperSquareOscillator: a square at the slave frequency hard-synced
// to the master, band-limited by polyBLEPs. Frequencies Q32, at most
// Plaits' maximum; Q29 output of (2x - 1).
class SuperSquareOscillator {
 public:
    void init() {
        master_phase_ = 0;
        slave_phase_ = 0;
        next_sample_ = 0;
        high_ = false;
        master_frequency_ = 0;
        slave_frequency_ = 42949673;  // 0.01
        master_edge_.init();
        slave_edge_.init();
    }

    void render(u32 master_frequency, u32 frequency, i32* out) {
        master_edge_.prepare(master_frequency_, master_frequency);
        slave_edge_.prepare(slave_frequency_, frequency);
        Ramp master_fm(static_cast<i32>(master_frequency_), static_cast<i32>(master_frequency));
        Ramp fm(static_cast<i32>(slave_frequency_), static_cast<i32>(frequency));
        i32 next_sample = next_sample_;
        for (unsigned i = 0; i < kChunk; ++i) {
            bool reset = false, transition_during_reset = false;
            i32 reset_time = 0;
            i32 this_sample = next_sample;  // Q30
            next_sample = 0;
            const u32 master = static_cast<u32>(master_fm.next());
            const u32 slave = static_cast<u32>(fm.next());

            const u32 previous_master = master_phase_;
            master_phase_ += master;
            if (master_phase_ < previous_master) {
                reset_time = master_edge_.at(master_phase_, master);
                const u32 at_reset = slave_phase_ + static_cast<u32>(mul(static_cast<i32>(slave), kOne31 - reset_time));
                reset = true;
                if (at_reset < slave_phase_) transition_during_reset = true;  // passed 1.0
                if (!high_ && at_reset >= kHalfCycle) transition_during_reset = true;
                if (at_reset >= kHalfCycle) {
                    this_sample -= this_blep(reset_time) >> 1;
                    next_sample -= next_blep(reset_time) >> 1;
                }
            }

            const u32 previous_slave = slave_phase_;
            slave_phase_ += slave;
            bool wrapped = slave_phase_ < previous_slave;  // Plaits' phase passes 1.0
            while (transition_during_reset || !reset) {
                if (!high_) {
                    if (!wrapped && slave_phase_ < kHalfCycle) break;
                    const i32 t = slave_edge_.at(slave_phase_ - kHalfCycle, slave);
                    this_sample += this_blep(t) >> 1;
                    next_sample += next_blep(t) >> 1;
                    high_ = true;
                }
                if (high_) {
                    if (!wrapped) break;
                    wrapped = false;
                    const i32 t = slave_edge_.at(slave_phase_, slave);
                    this_sample -= this_blep(t) >> 1;
                    next_sample -= next_blep(t) >> 1;
                    high_ = false;
                }
            }
            if (reset) {
                slave_phase_ = static_cast<u32>(mul(static_cast<i32>(slave), reset_time));
                high_ = false;
            }
            next_sample += slave_phase_ < kHalfCycle ? 0 : kOne30;
            out[i] = this_sample - kOne29;
        }
        master_frequency_ = static_cast<u32>(master_fm.value);
        slave_frequency_ = static_cast<u32>(fm.value);
        next_sample_ = next_sample;
    }

 private:
    u32 master_phase_, slave_phase_;
    i32 next_sample_;
    bool high_;
    u32 master_frequency_, slave_frequency_;
    EdgeTimer master_edge_, slave_edge_;
};

// Plaits' NESTriangleOscillator<5>: the NES's 32-step triangle, its steps
// band-limited by polyBLEPs, fading into a naive triangle with integrated
// BLEPs between 1/64 and 1/32 cycle a sample. Q29 output.
class NesTriangleOscillator {
 public:
    void init() {
        phase_ = 0;
        step_ = 0;
        ascending_ = true;
        next_sample_ = 0;
        frequency_ = 4294967;  // 0.001
        edge_.init();
    }

    void render(u32 frequency, i32* out) {
        if (frequency > kMaxFrequency) frequency = kMaxFrequency;
        edge_.prepare(frequency_, frequency);
        Ramp fm(static_cast<i32>(frequency_), static_cast<i32>(frequency));
        i32 next_sample = next_sample_;
        for (unsigned i = 0; i < kChunk; ++i) {
            const u32 f = static_cast<u32>(fm.next());
            const u32 previous = phase_;
            phase_ += f;
            const bool wrap = phase_ < previous;  // Plaits' phase passes 1.0
            // (f - 1/64) * 64 within 0..1: from the NES steps to the naive triangle.
            const i32 fade = f <= (1u << 26) ? 0 : f >= (1u << 27) ? kOne31 : static_cast<i32>((f - (1u << 26)) << 5);
            const i32 nes_gain = kOne31 - fade;
            // Plaits' 4 f tri_gain, in output units (times the scale 4 / 30): 8 f fade, Q29.
            const i32 corner = mul(static_cast<i32>(f), fade);

            i32 this_sample = next_sample;  // the scaled output + 1, Q29
            next_sample = 0;
            // The triangle's top.
            if (ascending_ && (wrap || phase_ >= kHalfCycle)) {
                if (corner) {
                    const i32 t = edge_.at(phase_ - kHalfCycle, f);
                    this_sample -= mul(this_integrated_blep(t), corner);
                    next_sample -= mul(next_integrated_blep(t), corner);
                }
                ascending_ = false;
            }
            const u32 next_step = phase_ >> 27;
            if (wrap || next_step != step_) {
                // A step of the NES triangle: up below the middle, down above,
                // none where it repeats a level (0 and 16).
                if (nes_gain && next_step != 0 && next_step != 16) {
                    const i32 d = mul(nes_gain, kStep);
                    const i32 t = edge_.at(phase_ & 0x7ffffffu, f);
                    const i32 a = mul(this_blep(t), d), b = mul(next_blep(t), d);
                    this_sample += next_step < 16 ? a : -a;
                    next_sample += next_step < 16 ? b : -b;
                }
                // The triangle's bottom.
                if (wrap) {
                    if (corner) {
                        const i32 t = edge_.at(phase_, f);
                        this_sample += mul(this_integrated_blep(t), corner);
                        next_sample += mul(next_integrated_blep(t), corner);
                    }
                    ascending_ = true;
                }
            }
            step_ = next_step;
            const i32 level = static_cast<i32>(step_ < 16 ? step_ : 31 - step_);
            next_sample += mul(nes_gain, level * kStep);
            // 2 phase or 2 - 2 phase, Q30; times 2 fade, Q29.
            const i32 triangle = static_cast<i32>((phase_ < kHalfCycle ? phase_ : 0u - phase_) >> 1);
            next_sample += mul(fade, triangle);
            out[i] = this_sample - kOne29;
        }
        frequency_ = static_cast<u32>(fm.value);
        next_sample_ = next_sample;
    }

 private:
    static const i32 kStep = 71582788;  // one step, the scale 4 / 30, Q29

    u32 phase_;
    u32 step_;
    bool ascending_;
    i32 next_sample_;
    u32 frequency_;
    EdgeTimer edge_;
};
}  // namespace chip

// Plaits' ChiptuneEngine, "chiptune": a square arpeggio over a chord and a
// NES triangle bass. With TRIG patched, as every Weave voice is, each note's
// rising edge selects the chord (HARMONICS: octave, fifth, sus4, minor, m7,
// m9, m11, 69, M9, M7, major) and the arpeggiator's pattern (TIMBRE: up,
// down, up and down or random, over one, two or four octaves), and steps
// the arpeggiator once. MORPH: the square's sync, from a narrow pulse
// through a square to a synced square up to five times its pitch. OUT: the
// arpeggio's note; AUX: the bass, an octave below the root, following the
// arpeggio's octave.
//
// Weave patches TRIG and never TIMBRE, with Plaits' attenuverters at 0, so
// Voice::Render passes set_envelope_shape(0) every block: the envelope's
// decay is then exactly 1 and its AUX amount 0, and OUT is gated by the
// envelope's state, 1 from the rising edge on (0 before it: after a model
// change mid-note, until the next note). The unpatched path (a chord with
// TIMBRE's inversion) is never used and not ported. Each Weave note
// restarts its engine, so the arpeggio's state lives with the track's
// voices (resume, hand_back): every note steps it, as every trigger does.
class ChiptuneEngine {
 public:
    static const bool kPorted = true;

    void init() {
        bass_.init();
        voice_.init();
        chords_.init();
        arpeggiator_.init();
        pattern_.init(12);
        random_.init();
        envelope_ = false;
        controls_.harmonics = controls_.timbre = controls_.morph = 0;
        controls_.trigger = 0;
        select();
    }

    // The arpeggio carries over from note to note: Plaits steps one voice's
    // with every trigger, Weave the track's (Shared), handed to the note's
    // engine before its first block and back after it.
    void resume(const chip::Arpeggiator& arpeggiator, const Random& random) {
        arpeggiator_ = arpeggiator;
        random_ = random;
    }
    void hand_back(chip::Arpeggiator& arpeggiator, Random& random) const {
        arpeggiator = arpeggiator_;
        random = random_;
    }

    void prepare(const Controls& c, u32) {
        controls_ = c;
        // shape = 0.995 morph; the slave's ratio 0.51 + 0.98 shape below 0.5,
        // 1 + 16 (shape - 0.5)^2 above, Q28.
        const i32 shape = mul(c.morph, 2136746240);
        const i32 above = shape - kOne30;
        sync_ = above < 0 ? 136902080 + mul(shape, 263066752) : (1 << 28) + mul(above, above) * 2;
    }

    void render(unsigned chunk, u32 f0, i32* out, i32* aux, bool want_out, bool want_aux) {
        if (chunk == 0 && (controls_.trigger & kTriggerRisingEdge)) {
            chords_.set_chord(controls_.harmonics);
            chords_.sort();
            const i32 pattern = pattern_.process(mul(controls_.timbre, 201326592));  // timbre * 12
            arpeggiator_.mode = pattern / 3;
            arpeggiator_.range = 1 << (pattern % 3);
            arpeggiator_.clock(chords_.num_notes(), random_);
            envelope_ = true;
            select();
        }
        if (want_out) {
            // f0 times the note's ratio and octave, beyond 1.0 saturated.
            const i64 note = static_cast<i64>(wide(f0, static_cast<u32>(note_.mantissa)) >> (31 - note_.shift));
            const i64 capped = note > 0xffffffffLL ? 0x100000000LL : note;
            const i64 slave = static_cast<i64>(wide(static_cast<u64>(capped), static_cast<u32>(sync_)) >> 28);
            voice_.render(note > kMaxFrequency ? kMaxFrequency : static_cast<u32>(note),
                          slave > kMaxFrequency ? kMaxFrequency : static_cast<u32>(slave), out);
            if (!envelope_)
                for (unsigned i = 0; i < kChunk; ++i) out[i] = 0;
        } else {
            for (unsigned i = 0; i < kChunk; ++i) out[i] = 0;
        }
        if (want_aux) {
            // f0 / 2 times the arpeggio's octave.
            const i64 bass = (static_cast<i64>(f0) << arpeggiator_.octave) >> 1;
            bass_.render(bass > kMaxFrequency ? kMaxFrequency : static_cast<u32>(bass), aux);
        } else {
            for (unsigned i = 0; i < kChunk; ++i) aux[i] = 0;
        }
    }

 private:
    // The arpeggio note's ratio to f0: its sorted chord note and octave.
    void select() {
        note_ = transposition(chords_.sorted[arpeggiator_.note] + arpeggiator_.octave * 12 * 65536);
    }

    chip::SuperSquareOscillator voice_;
    chip::NesTriangleOscillator bass_;
    chip::Chords chords_;
    chip::Arpeggiator arpeggiator_;
    chip::Quantizer pattern_;
    Random random_;
    bool envelope_;  // Plaits' envelope_state_, 0 or 1 with shape 0
    Transposition note_;
    // Per block.
    Controls controls_;
    i32 sync_;
};
}  // namespace weave
