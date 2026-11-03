# Tables of Plaits' chord engine (model chord) and string machine engine
# (model strmach), for tools/tables.py, from the pinned upstream sources:
#   chord_ratios          ChordBank's 11 chords of 4 notes (plaits/dsp/chords/
#                         chord_bank.cc, without JON_CHORDS), each note's
#                         0.998f * 2^(semitones / 12) in Q30: the ratio of its
#                         frequency to the note's, with both engines' detune
#   chord_registrations   ChordEngine's 8 divide-down registrations of 6
#                         footages (saw and square 8', 4', 2'), Q29
#   chord_fade_points     where each of its 5 voices crossfades from the
#                         divide-down to the wavetable voice (MORPH), Q31
#   chord_waves           where its 15 wavetable waves start in
#                         kIntegratedWaves (bank * 64 + row * 8 + column) * 132
#   string_machine_registrations
#                         StringMachineEngine's 11 registrations, Q29
# Every constant is read as the float32 Plaits stores; the semitones go
# through an exact 2^x, as the comparison's exact SemitonesToRatio does.
import re
import struct
import sys

WAVE_SIZE = 132


def f32(value):
    return struct.unpack('<f', struct.pack('<f', value))[0]


def floats(text):
    text = re.sub(r'//[^\n]*', '', text)
    return [f32(float(v)) for v in re.findall(r'-?\d+\.\d*(?=f)', text)]


def block(source, pattern, path):
    match = re.search(pattern + r'\s*=\s*\{(.*?)\n\};', source, re.S)
    if not match:
        sys.exit(f'{pattern} not found in {path}')
    return match.group(1)


def fixed(value, bits):
    return min((1 << 31) - 1, int(round(value * (1 << bits))))


def tables(resources, upstream, helpers):
    dsp = upstream / 'plaits' / 'dsp'
    bank_path = dsp / 'chords' / 'chord_bank.cc'
    chord_path = dsp / 'engine' / 'chord_engine.cc'
    machine_path = dsp / 'engine2' / 'string_machine_engine.cc'
    bank = bank_path.read_text(encoding='utf-8')
    # Plaits' own chords follow the #else of JON_CHORDS.
    chords = floats(block(bank.split('#else', 1)[1], r'ChordBank::chords_\[kChordNumChords\]\[kChordNumNotes\]', bank_path))
    if len(chords) != 11 * 4:
        sys.exit(f'{bank_path}: {len(chords)} chord notes, not 44')
    detune = f32(0.998)
    ratios = [int(round(detune * 2.0 ** (s / 12.0) * (1 << 30))) for s in chords]

    chord = chord_path.read_text(encoding='utf-8')
    chord_registrations = floats(block(chord, r'registrations\[kRegistrationTableSize\]\[kChordNumHarmonics \* 2\]', chord_path))
    fade_points = floats(block(chord, r'fade_point\[kChordNumVoices\]', chord_path))
    waves = [(int(b) * 64 + int(r) * 8 + int(c)) * WAVE_SIZE
             for b, r, c in re.findall(r'WAVE\((\d+), (\d+), (\d+)\)', block(chord, r'const int16_t\* const wavetable\[\]', chord_path))]
    machine = machine_path.read_text(encoding='utf-8')
    machine_registrations = floats(block(machine, r'registrations\[kRegistrationTableSize\]\[kChordNumHarmonics \* 2\]', machine_path))
    if len(chord_registrations) != 8 * 6 or len(fade_points) != 5 or len(waves) != 15 or len(machine_registrations) != 11 * 6:
        sys.exit('chord_engine.cc or string_machine_engine.cc changed: review tools/tables_chords.py')
    return [
        ("Plaits' chords (ChordBank), 11 of 4 notes: 0.998 * 2^(semitones / 12), Q30.",
         'u32', 'kChordRatios', ratios, 4),
        ("Plaits' ChordEngine registrations, 8 of 6 footages, Q29.",
         'i32', 'kChordRegistrations', [fixed(v, 29) for v in chord_registrations], 6),
        ("Plaits' ChordEngine fade points, divide-down to wavetable per voice, Q31.",
         'i32', 'kChordFadePoints', [fixed(v, 31) for v in fade_points], 5),
        ("Plaits' ChordEngine waves, offsets into kIntegratedWaves.",
         'u16', 'kChordWaves', waves, 8),
        ("Plaits' StringMachineEngine registrations, 11 of 6 footages, Q29.",
         'i32', 'kStringMachineRegistrations', [fixed(v, 29) for v in machine_registrations], 6),
    ]
