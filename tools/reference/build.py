# Builds and runs the comparison of Weave's engines with upstream Plaits:
# upstream.cpp compiles the pinned float code, port.cpp this repository's
# fixed-point engines, compare.cpp links both into local/reference/compare.
# From the repository root, after tools/reference/upstream.py:
#   python tools/reference/build.py [--cxx clang++] [--sdk ../open-xy] [compare's arguments]
import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
UPSTREAM = ROOT / 'local' / 'upstream'
HERE = Path(__file__).resolve().parent / 'plaits'
EURORACK = ['plaits/dsp/engine/virtual_analog_engine.cc', 'plaits/dsp/engine/waveshaping_engine.cc',
            'plaits/dsp/engine/fm_engine.cc', 'plaits/dsp/engine/grain_engine.cc', 'plaits/resources.cc']
STMLIB = ['dsp/units.cc']


def run(command):
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode:
        sys.exit(f'{" ".join(map(str, command[:3]))} ... failed:\n{result.stdout}{result.stderr}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cxx', default=shutil.which('clang++') or 'c++', help='host C++ compiler')
    parser.add_argument('--sdk', default=str(ROOT.parent / 'open-xy'), help='the Open-XY SDK checkout')
    parser.add_argument("run", nargs="*", help="arguments for compare instead, such as dump 1 220 0.5 0.5 0.5 0 32")
    args = parser.parse_args()
    eurorack, stmlib = UPSTREAM / 'eurorack', UPSTREAM / 'stmlib'
    if not (eurorack / '.git').exists() or not (stmlib / '.git').exists():
        sys.exit('Fetch the upstream code first: python tools/reference/upstream.py')
    out = ROOT / 'local' / 'reference'
    out.mkdir(parents=True, exist_ok=True)
    # Plaits' SemitonesToRatio truncates to 1/256 semitone (up to 0.4 cents),
    # which drifts its oscillators apart from any exact rendering within a
    # second. The reference gets an exact one; nothing else changes.
    exact = out / 'exact' / 'stmlib' / 'dsp'
    exact.mkdir(parents=True, exist_ok=True)
    units = (stmlib / 'dsp' / 'units.h').read_text(encoding='utf-8')
    quantized = '''  return lut_pitch_ratio_high[pitch_integral] * \\
      lut_pitch_ratio_low[static_cast<int32_t>(pitch_fractional * 256.0f)];'''
    if quantized not in units:
        sys.exit('stmlib/dsp/units.h changed: review the exact-pitch override')
    (exact / 'units.h').write_text(units.replace(
        quantized, '  return powf(2.0f, (pitch_integral - 128 + pitch_fractional) / 12.0f);'), encoding='utf-8')
    # Plaits' absolute pitches (Grain's formant, FM's note-based taming) are
    # in Hz at its 47,872 Hz rate; Weave's at 44.1 kHz. The reference runs at
    # 44.1 kHz, so both play the same Hz in the same cycles per sample.
    rate = out / 'exact' / 'plaits' / 'dsp'
    rate.mkdir(parents=True, exist_ok=True)
    dsp = (eurorack / 'plaits' / 'dsp' / 'dsp.h').read_text(encoding='utf-8')
    rates = ['static const float kSampleRate = 48000.0f;', 'static const float kCorrectedSampleRate = 47872.34f;']
    if not all(r in dsp for r in rates):
        sys.exit('plaits/dsp/dsp.h changed: review the 44.1 kHz override')
    (rate / 'dsp.h').write_text(dsp.replace(rates[0], 'static const float kSampleRate = 44100.0f;').replace(
        rates[1], 'static const float kCorrectedSampleRate = 44100.0f;'), encoding='utf-8')
    objects = []
    # Upstream as its makefile builds it for tests: float, warnings off.
    for source in [HERE / 'upstream.cpp', *(eurorack / s for s in EURORACK), *(stmlib / s for s in STMLIB)]:
        obj = out / (source.stem + '.upstream.o')
        run([args.cxx, '-std=c++14', '-O2', '-w', '-DTEST', '-include', 'cmath', f'-I{out / "exact"}',
             f'-I{eurorack}', f'-I{UPSTREAM}', f'-I{HERE}',
             '-c', str(source), '-o', str(obj)])
        objects.append(obj)
    # The port as the SDK compiles a machine for the host.
    for source in [HERE / 'port.cpp', HERE / 'compare.cpp', ROOT / 'machines' / 'weave' / 'tables.cpp']:
        obj = out / (source.stem + '.o')
        run([args.cxx, '-std=c++11', '-O2', '-Wall', '-Werror', f'-I{Path(args.sdk) / "sdk" / "include"}',
             f'-I{ROOT / "machines" / "weave"}', f'-I{HERE}', '-c', str(source), '-o', str(obj)])
        objects.append(obj)
    binary = out / ('compare' + ('.exe' if os.name == 'nt' else ''))
    run([args.cxx, *map(str, objects), '-o', str(binary)])
    sys.exit(subprocess.run([str(binary), *args.run]).returncode)


if __name__ == '__main__':
    main()
