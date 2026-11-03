# Tables of the physical models (machines/weave/string_model.h and modal.h),
# appended to tables.h and tables.cpp by tools/tables.py (protocol at its top):
#   kStringSvfShift   Plaits' lut_svf_shift, the string's delay compensation for
#                     its damping filter, by cutoff in semitones (0..256), Q31
#   kModalStiffness   Plaits' lut_stiffness, the partials' stretch by structure
#                     (65 points over 0..1), Q29
#   kModalAmplitude   the 24 modes' amplitudes, as Resonator::Init draws them
#                     from stmlib's approximate CosineOscillator at 0.015, in
#                     float as Plaits computes them, Q31
import struct


def f32(x):
    """x rounded to a float, as Plaits' float arithmetic rounds each step."""
    return struct.unpack('<f', struct.pack('<f', x))[0]


def mode_amplitudes(position=0.015, count=24):
    # stmlib CosineOscillator::InitApproximate, Start and Next, times 0.25.
    frequency, sign = f32(f32(position) - f32(0.25)), 16.0
    if frequency < 0.0:
        frequency = -frequency
    elif frequency > 0.5:
        frequency = f32(frequency - 0.5)
    else:
        sign = -16.0
    coefficient = f32(f32(sign * frequency) * f32(1.0 - f32(2.0 * frequency)))
    y1, y0 = f32(coefficient * 0.25), 0.5
    amplitudes = []
    for _ in range(count):
        value = y0
        y0, y1 = f32(f32(coefficient * y0) - y1), value
        amplitudes.append(f32(f32(value + 0.5) * 0.25))
    return amplitudes


def tables(resources, upstream, helpers):
    shift = helpers.upstream_table(resources, 'lut_svf_shift')
    stiffness = helpers.upstream_table(resources, 'lut_stiffness')
    return [
        ("Plaits' lut_svf_shift: the string's delay compensation by damping cutoff (semitones), Q31.",
         'i32', 'kStringSvfShift', [min((1 << 31) - 1, round(v * (1 << 31))) for v in shift], 8),
        ("Plaits' lut_stiffness: the modes' stretch by structure, 64 intervals, Q29.",
         'i32', 'kModalStiffness', [round(v * (1 << 29)) for v in stiffness], 8),
        ("The modal resonator's 24 mode amplitudes (Resonator::Init), Q31.",
         'i32', 'kModalAmplitude', [round(v * (1 << 31)) for v in mode_amplitudes()], 8),
    ]
