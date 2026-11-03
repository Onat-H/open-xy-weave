# Generates machines/weave/tables.h (declarations) and tables.cpp (the data)
# from upstream Plaits' resources.cc at the pinned commit (python
# tools/reference/upstream.py fetches it). One translation unit holds the
# data, so the engine and the display share a single copy:
#   sine            Plaits' lut_sine, first 513 points (512 intervals), Q30
#   fold, fold_2    Plaits' Hermite interpolation of lut_fold/lut_fold_2,
#                   evaluated at 4097 points so a linear lookup replaces it, Q14
#   waveshapers     Plaits' five int16 waveshaper tables, verbatim
#   exp2, exp2_fine 2^(i/256) for i < 256 and 2^(i/65536) for i <= 256, Q30:
#                   their product is 2^x for a Q24 octave fraction (transposition)
#   log2            log2(1 + i/32) for 0 <= i <= 32, Q16 (a frequency's MIDI note)
#   fm_ratio        Plaits' lut_fm_frequency_quantizer, semitones in Q16
#   fir_4x          Plaits' lut_4x_downsampler_fir, Q31
#   integrated      Plaits' wav_integrated_waves, verbatim: 192 waves of 132 samples
#   wave_offset     where each of the wavetable engine's 4 x 64 waves starts in
#                   it; the fourth bank reshuffles the others (w * 101 % 192),
#                   as WavetableEngine::LoadUserData does without user data
# Each tools/tables_<name>.py adds the tables of the engines it belongs to:
# it defines tables(resources, upstream, helpers), resources being the text
# of resources.cc, upstream the eurorack checkout and helpers this module,
# and returns (comment, C type, name, values, values per row) for each
# one-dimensional table, appended after these in name order of the modules.
# From the repository root:
#   python tools/tables.py           write both files
#   python tools/tables.py --check   fail if either differs
import argparse
import importlib.util
import math
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RESOURCES = ROOT / 'local' / 'upstream' / 'eurorack' / 'plaits' / 'resources.cc'
HEADER = ROOT / 'machines' / 'weave' / 'tables.h'
SOURCE = ROOT / 'machines' / 'weave' / 'tables.cpp'
FOLD_INTERVALS = 4096
WAVES, WAVE_SIZE = 192, 132  # 128 samples a cycle and 4 for interpolation
WAVESHAPERS = ['lut_ws_inverse_tan', 'lut_ws_inverse_sin', 'lut_ws_linear', 'lut_ws_bump', 'lut_ws_double_bump']


def upstream_table(source, name):
    match = re.search(r'const (?:float|int16_t) %s\[\] = \{(.*?)\};' % name, source, re.S)
    if not match:
        sys.exit(f'{name} not found in {RESOURCES}')
    return [float(v) for v in match.group(1).split(',') if v.strip()]


def hermite(table, index, size):
    # stmlib::InterpolateHermite on table + 1, as WaveshapingEngine calls it.
    index *= size
    integral = int(index)
    f = index - integral
    xm1, x0, x1, x2 = (table[integral + k] for k in range(4))
    c = (x1 - xm1) * 0.5
    v = x0 - x1
    w = c + v
    a = w + v + (x2 - x0) * 0.5
    b_neg = w + a
    return (((a * f) - b_neg) * f + c) * f + x0


def quantize(value, scale, bits=16):
    limit = (1 << (bits - 1)) - 1
    return max(-limit, min(limit, int(round(value * scale))))


def rows(values, per_row=12):
    text = [', '.join(str(v) for v in values[i:i + per_row]) for i in range(0, len(values), per_row)]
    return ',\n    '.join(text)


def generate():
    if not RESOURCES.is_file():
        sys.exit('Fetch the upstream code first: python tools/reference/upstream.py')
    source = RESOURCES.read_text(encoding='utf-8')
    # One step short of +-1.0, so a raised sine (1 + sine) stays inside Q30's range.
    sine = [max(1 - (1 << 30), min((1 << 30) - 1, int(round(v * (1 << 30))))) for v in upstream_table(source, 'lut_sine')[:513]]
    folds = {}
    for name in ('lut_fold', 'lut_fold_2'):
        table = upstream_table(source, name)
        folds[name] = [quantize(hermite(table, k / FOLD_INTERVALS, 512.0), 16384) for k in range(FOLD_INTERVALS + 1)]
    waveshapers = [[int(v) for v in upstream_table(source, n)] for n in WAVESHAPERS]
    exp2 = [int(round(2 ** (i / 256) * (1 << 30))) for i in range(256)]
    exp2_fine = [int(round(2 ** (i / 65536) * (1 << 30))) for i in range(257)]
    log2 = [int(round(math.log2(1 + i / 32) * 65536)) for i in range(33)]
    fm_ratio = [int(round(v * 65536)) for v in upstream_table(source, 'lut_fm_frequency_quantizer')]
    fir_4x = [int(round(v * (1 << 31))) for v in upstream_table(source, 'lut_4x_downsampler_fir')]
    integrated = [int(v) for v in upstream_table(source, 'wav_integrated_waves')]
    if len(integrated) != WAVES * WAVE_SIZE:
        sys.exit(f'wav_integrated_waves has {len(integrated)} samples, not {WAVES * WAVE_SIZE}')
    wave_offset = [(i if i < WAVES else i * 101 % WAVES) * WAVE_SIZE for i in range(256)]
    extra = []
    for path in sorted((ROOT / 'tools').glob('tables_*.py')):
        spec = importlib.util.spec_from_file_location(path.stem, path)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        extra += module.tables(source, RESOURCES.parents[1], sys.modules[__name__])
    notice = ('// Generated by tools/tables.py from Mutable Instruments Plaits (MIT, Emilie\n'
              '// Gillet; see vendor/LICENSE). Edit the generator, not this file.\n')
    header = ''.join([
        '#pragma once\n', notice,
        '#include <opxy/types.hpp>\n\n',
        'namespace weave {\n',
        f'const unsigned kFoldIntervals = {FOLD_INTERVALS};\n',
        '// Plaits lut_sine over one cycle, Q30.\n',
        'extern const opxy::i32 kSine[513];\n',
        "// Plaits' Hermite-interpolated wavefolders over index 0..1, Q14.\n",
        f'extern const opxy::i16 kFold[{FOLD_INTERVALS + 1}];\n',
        f'extern const opxy::i16 kFold2[{FOLD_INTERVALS + 1}];\n',
        "// Plaits' waveshaper tables (inverse tan, inverse sin, linear, bump, double bump).\n",
        'extern const opxy::i16 kWaveshapers[5][257];\n',
        '// 2^(i/256) and 2^(i/65536), Q30.\n',
        'extern const opxy::i32 kExp2[256];\n',
        'extern const opxy::i32 kExp2Fine[257];\n',
        '// log2(1 + i/32), Q16.\n',
        'extern const opxy::i32 kLog2[33];\n',
        "// Plaits' FM ratio quantizer, semitones Q16, and 4x downsampler taps, Q31.\n",
        f'extern const opxy::i32 kFmRatio[{len(fm_ratio)}];\n',
        'extern const opxy::i32 kFir4x[4];\n',
        "// Plaits' integrated waves, and where each of the 4 banks of 64 waves starts.\n",
        f'extern const opxy::i16 kIntegratedWaves[{WAVES * WAVE_SIZE}];\n',
        'extern const opxy::u16 kWaveOffset[256];\n',
        *(f'// {comment}\nextern const opxy::{ctype} {name}[{len(values)}];\n' for comment, ctype, name, values, _ in extra),
        '}  // namespace weave\n',
    ])
    source = ''.join([
        notice,
        '#include "tables.h"\n\n',
        'namespace weave {\n',
        f'const opxy::i32 kSine[513] = {{\n    {rows(sine, 8)}\n}};\n\n',
        f'const opxy::i16 kFold[{FOLD_INTERVALS + 1}] = {{\n    {rows(folds["lut_fold"])}\n}};\n\n',
        f'const opxy::i16 kFold2[{FOLD_INTERVALS + 1}] = {{\n    {rows(folds["lut_fold_2"])}\n}};\n\n',
        'const opxy::i16 kWaveshapers[5][257] = {\n',
        ''.join(f'  {{\n    {rows(w)}\n  }},\n' for w in waveshapers),
        '};\n\n',
        f'const opxy::i32 kExp2[256] = {{\n    {rows(exp2, 8)}\n}};\n\n',
        f'const opxy::i32 kExp2Fine[257] = {{\n    {rows(exp2_fine, 8)}\n}};\n\n',
        f'const opxy::i32 kLog2[33] = {{\n    {rows(log2, 8)}\n}};\n\n',
        f'const opxy::i32 kFmRatio[{len(fm_ratio)}] = {{\n    {rows(fm_ratio, 8)}\n}};\n\n',
        f'const opxy::i32 kFir4x[4] = {{{", ".join(map(str, fir_4x))}}};\n\n',
        f'const opxy::i16 kIntegratedWaves[{WAVES * WAVE_SIZE}] = {{\n    {rows(integrated)}\n}};\n\n',
        f'const opxy::u16 kWaveOffset[256] = {{\n    {rows(wave_offset)}\n}};\n',
        *(f'\nconst opxy::{ctype} {name}[{len(values)}] = {{\n    {rows(values, per_row)}\n}};\n'
          for _, ctype, name, values, per_row in extra),
        '}  // namespace weave\n',
    ])
    return {HEADER: header, SOURCE: source}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true', help='fail if tables.h or tables.cpp differs from the generator')
    args = parser.parse_args()
    for path, text in generate().items():
        if args.check:
            if not path.is_file() or path.read_text(encoding='utf-8') != text:
                sys.exit(f'{path} is stale: run python tools/tables.py')
            print(f'{path} matches the generator')
        else:
            path.write_text(text, encoding='utf-8', newline='\n')
            print(f'Wrote {path}')


if __name__ == '__main__':
    main()
