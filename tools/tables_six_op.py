# Tables of Plaits' 6-operator FM engine (models 6op 1 to 6op 3), for
# tools/tables.py, from the pinned upstream sources: its three factory banks
# (syx_bank_0..2 in resources.cc, 32 DX7 patches each) unpacked as
# fm::Patch::Unpack does, and everything fm::Voice::Setup, the envelopes'
# Set and fm::Lfo::Set derive from a patch, computed once here in float32 as
# Plaits computes it at 44.1 kHz (the DX7's own rate, where the envelopes'
# scale is exactly 1). The voices read them from flash. Patch p is bank * 32
# + index; operator q is p * 6 + n, n = 0 being the DX7's OP6 (the SysEx
# order Plaits keeps).
#   six_op_algorithms   fm::Algorithms<6>::opcodes_, 32 x 6 opcodes as
#                       algorithms.cc writes them (destination in bits 0-1,
#                       additive 2, source 4-5, feedback source 6)
#   six_op_patch        per patch: algorithm (bits 0-4), feedback (5-7),
#                       oscillator key sync (8), LFO waveform (9-11) and its
#                       key sync (12)
#   six_op_lfo_rate     the LFO's phase increment over a 16-sample render, Q32
#   six_op_lfo_delay    its delay ramp's two increments over a render, Q31,
#                       held at 1.0
#   six_op_lfo_depth    amplitude depth (Q31) and pitch depth, octaves (Q29)
#   six_op_pitch_level  the pitch envelope's 4 levels, octaves, Q24
#   six_op_pitch_rate   its 4 increments a sample, as rates below
#   six_op_ratio        per operator: the frequency ratio's float32 mantissa
#                       (bit 31 set), or a fixed frequency's increment, Q32
#   six_op_operator     the ratio's shift (bits 0-5), fixed frequency (6),
#                       rate scaling (7-9), amplitude modulation sensitivity
#                       (10-11), velocity sensitivity (12-14), level headroom
#                       127 - TL (15-21), left and right curves (22-25)
#   six_op_scaling      keyboard scaling: break point, left and right depth,
#                       a byte each
#   six_op_level        the envelope's 4 levels in 1/16 (Plaits' 0.125 TL)
#   six_op_rate         its 4 increments a sample: a float32's 24-bit
#                       mantissa m and a shift s in the top byte, m / 2^s
#   six_op_cube_root    fm::lut_cube_root (velocity), Q30
#   six_op_amp_mod_sensitivity  fm::lut_amp_mod_sensitivity, Q30
#   six_op_soft_clip    stmlib's SoftClip over 0..4 in 256 steps, Q30
import math
import re
import struct
import sys

BANKS, PATCHES, OPERATORS, SYX_SIZE = 3, 32, 6, 128
SAMPLE_RATE = 44100.0


def f32(value):
    return struct.unpack('<f', struct.pack('<f', value))[0]


def block(source, pattern, path):
    match = re.search(pattern + r'\s*=\s*\{(.*?)\n\};', source, re.S)
    if not match:
        sys.exit(f'{pattern} not found in {path}')
    return match.group(1)


def floats(text):
    text = re.sub(r'//[^\n]*', '', text)
    return [f32(float(v)) for v in re.findall(r'-?\d+\.\d*(?=f)', text)]


def bank(resources, n):
    data = [int(v) for v in block(resources, r'const uint8_t syx_bank_%d\[\]' % n, 'resources.cc').split(',') if v.strip()]
    if len(data) != PATCHES * SYX_SIZE:
        sys.exit(f'syx_bank_{n} has {len(data)} bytes, not {PATCHES * SYX_SIZE}')
    return data


def opcodes(source, path):
    # The 6-operator table of algorithms.cc, its macros evaluated.
    text = block(source, r'const uint8_t Algorithms<6>::opcodes_\[32\]\[6\]', path)
    values = {'FB': 0x70, 'FB_SRC': 0x40, 'FB_DST': 0x30, 'NO_MOD': 0, 'OUTPUT': 0x04}
    codes = []
    for line in text.splitlines():
        if '// Op' not in line:
            continue
        code = 0
        for token in line.split('//')[0].strip().rstrip(',').split('|'):
            token = token.strip()
            call = re.fullmatch(r'(MOD|OUT|ADD)\((\d)\)', token)
            if call:
                n = int(call.group(2))
                code |= {'MOD': n << 4, 'OUT': n, 'ADD': n | 0x04}[call.group(1)]
            elif token in values:
                code |= values[token]
            else:
                sys.exit(f'{path}: unknown opcode {token}')
        codes.append(code)
    if len(codes) != 32 * OPERATORS:
        sys.exit(f'{path}: {len(codes)} opcodes, not {32 * OPERATORS}')
    return codes


# stmlib's SemitonesToRatio as the comparison overrides it (powf), and its
# Safe variant, in float32.
def semitones_to_ratio(semitones):
    pitch = f32(semitones + 128.0)
    integral = int(pitch)
    fractional = f32(pitch - integral)
    return f32(2.0 ** f32(f32((integral - 128) + fractional) / 12.0))


def semitones_to_ratio_safe(semitones):
    scale = 1.0
    while semitones > 120.0:
        semitones = f32(semitones - 120.0)
        scale *= 1024.0
    while semitones < -120.0:
        semitones = f32(semitones + 120.0)
        scale /= 1024.0
    return f32(scale * semitones_to_ratio(semitones))


def operator_level(level):
    if level < 20:
        return (level * (36 - level)) >> 3 if level < 15 else 27 + level
    return level + 28


def rate_word(value):
    # A float32 increment as its 24-bit mantissa and a shift: m / 2^s.
    if value == 0.0:
        return 0
    m, e = math.frexp(value)  # value = m 2^e, 0.5 <= m < 1
    mantissa = int(m * (1 << 24))
    shift = 24 - e
    if mantissa * 2.0 ** -shift != value or not 0 <= shift < 256:
        sys.exit(f'increment {value} is not a float32 in range')
    return (shift << 24) | mantissa


def operator_envelope(rates, levels, global_level, f):
    # fm::OperatorEnvelope::Set.
    level = []
    for i in range(4):
        scaled = (operator_level(levels[i]) & ~1) + global_level - 133
        level.append(0.125 * (0.5 if scaled < 1 else float(scaled)))
    increments = []
    for i in range(4):
        rate_scaled = (rates[i] * 41) >> 6
        increment = f32(float((4 + (rate_scaled & 3)) << (2 + (rate_scaled >> 2))) / float(1 << 24))
        start, end = level[(i - 1) % 4], level[i]
        if start == end:
            increment = f(increment * f(0.6))
            if i == 0 and not levels[i]:
                increment = f(increment * 20.0)
        elif start < end:
            start, end = max(f(6.7), start), max(f(6.7), end)
            increment = 1.0 if start == end else f(increment * f(f(7.2) / f(end - start)))
        else:
            increment = f(increment * f(1.0 / f(start - end)))
        increments.append(increment)
    return level, increments


def pitch_envelope(rates, levels, f):
    # fm::PitchEnvelope::Set with PitchEnvelopeLevel and PitchEnvelopeIncrement.
    level = []
    for l in levels:
        x = f(f(float(l) - 50.0) / 32.0)
        tail = max(f(abs(f(x + f(0.02))) - 1.0), 0.0)
        level.append(f(x * f(1.0 + f(f(tail * tail) * f(5.3056)))))
    increments = []
    for i in range(4):
        r = f(float(rates[i]) * f(0.01))
        r4 = f(f(f(r * r) * r) * r)
        increment = f(f(1.0 + f(f(192.0 * r) * f(r4 + f(0.3333)))) / f(f(21.3) * SAMPLE_RATE))
        start, end = level[(i - 1) % 4], level[i]
        if start != end:
            increment = f(increment * f(1.0 / f(abs(f(start - end)))))
        elif i != 3:
            increment = f(0.2)
        increments.append(increment)
    return level, increments


def fixed(value, bits, limit=(1 << 31) - 1):
    return min(limit, int(round(value * (1 << bits))))


def tables(resources, upstream, helpers):
    fm = upstream / 'plaits' / 'dsp' / 'fm'
    units_path, algorithms_path = fm / 'dx_units.cc', fm / 'algorithms.cc'
    units = units_path.read_text(encoding='utf-8')
    coarse = floats(block(units, r'const float lut_coarse\[32\]', units_path))
    ams = floats(block(units, r'const float lut_amp_mod_sensitivity\[4\]', units_path))
    pms = floats(block(units, r'const float lut_pitch_mod_sensitivity\[8\]', units_path))
    cube_root = floats(block(units, r'const float lut_cube_root\[17\]', units_path))
    if (len(coarse), len(ams), len(pms), len(cube_root)) != (32, 4, 8, 17):
        sys.exit(f'{units_path}: unexpected table sizes')
    algorithms = opcodes(algorithms_path.read_text(encoding='utf-8'), algorithms_path)
    f = f32
    one_hz = f(1.0 / SAMPLE_RATE)
    k_lfo = f(0.005865)

    patch_words, lfo_rate, lfo_delay, lfo_depth = [], [], [], []
    pitch_level, pitch_rate = [], []
    ratio, operator, scaling, level, rate = [], [], [], [], []
    for b in range(BANKS):
        data = bank(resources, b)
        for p in range(PATCHES):
            d = data[p * SYX_SIZE:(p + 1) * SYX_SIZE]
            # fm::Patch::Unpack.
            algorithm, feedback, sync = d[110] & 0x1f, d[111] & 0x7, (d[111] >> 3) & 1
            lfo = [min(d[112] & 0x7f, 99), min(d[113] & 0x7f, 99), min(d[114] & 0x7f, 99), min(d[115] & 0x7f, 99)]
            lfo_sync, waveform, sensitivity = d[116] & 1, min((d[116] >> 1) & 7, 5), d[116] >> 4
            if sensitivity > 7:
                sys.exit(f'bank {b} patch {p}: pitch modulation sensitivity {sensitivity}')
            patch_words.append(algorithm | feedback << 5 | sync << 8 | waveform << 9 | lfo_sync << 12)
            # fm::Lfo::Set, LFOFrequency and LFODelay; Step adds 16 times each increment.
            rate_scaled = 1 if lfo[0] == 0 else (lfo[0] * 165) >> 6
            rate_scaled *= 11 if rate_scaled < 160 else 11 + ((rate_scaled - 160) >> 4)
            frequency = f(f(float(rate_scaled) * k_lfo) * one_hz)
            lfo_rate.append(int(round(f(16.0 * frequency) * 2.0 ** 32)))
            if lfo[1] == 0:
                delays = [100000.0, 100000.0]
            else:
                n = 99 - lfo[1]
                n = (16 + (n & 15)) << (1 + (n >> 4))
                delays = [f(float(n) * k_lfo), f(float(max(0x80, n & 0xff80)) * k_lfo)]
            lfo_delay += [fixed(f(16.0 * f(x * one_hz)), 31, 1 << 31) for x in delays]
            lfo_depth.append(fixed(f(float(lfo[3]) * f(0.01)), 31))
            lfo_depth.append(fixed(f(f(float(lfo[2]) * f(0.01)) * pms[sensitivity]), 29))
            levels, increments = pitch_envelope([min(d[102 + j] & 0x7f, 99) for j in range(4)],
                                                [min(d[106 + j] & 0x7f, 99) for j in range(4)], f)
            pitch_level += [fixed(x, 24) if x >= 0 else -fixed(-x, 24) for x in levels]
            pitch_rate += [rate_word(x) for x in increments]
            for n in range(OPERATORS):
                o = d[n * 17:(n + 1) * 17]
                rates = [min(o[j] & 0x7f, 99) for j in range(4)]
                env_levels = [min(o[4 + j] & 0x7f, 99) for j in range(4)]
                break_point, left_depth, right_depth = min(o[8] & 0x7f, 99), min(o[9] & 0x7f, 99), min(o[10] & 0x7f, 99)
                left_curve, right_curve = o[11] & 3, (o[11] >> 2) & 3
                rate_scaling, amp_sensitivity, velocity = o[12] & 7, o[13] & 3, (o[13] >> 2) & 7
                op_level, mode, coarse_index = min(o[14] & 0x7f, 99), o[15] & 1, (o[15] >> 1) & 0x1f
                fine, detune = min(o[16] & 0x7f, 99), min((o[12] >> 3) & 0xf, 14)
                # FrequencyRatio, as fm::Voice::Setup stores it.
                factor = f(1.0 + f(f(0.01) * float(fine))) if mode == 0 and fine else 1.0
                base = coarse[coarse_index] if mode == 0 else f(float((coarse_index & 3) * 100 + fine) * f(0.39864))
                base = f(base + f(f(float(detune) - 7.0) * f(0.015)))
                r = f(semitones_to_ratio_safe(base) * factor)
                if mode == 0:
                    m, e = math.frexp(r)  # r = m 2^e: increment = f0 * mantissa >> (32 - e)
                    mantissa, shift = int(m * 2.0 ** 32), 32 - e
                    if mantissa * 2.0 ** (e - 32) != r or not 0 < shift < 64:
                        sys.exit(f'ratio {r} out of range')
                else:
                    mantissa, shift = int(min(f(r * one_hz), 0.5) * 2.0 ** 32), 0
                global_level = operator_level(op_level)
                ratio.append(mantissa)
                operator.append(shift | mode << 6 | rate_scaling << 7 | amp_sensitivity << 10 | velocity << 12 |
                                (127 - global_level) << 15 | left_curve << 22 | right_curve << 24)
                scaling.append(break_point | left_depth << 8 | right_depth << 16)
                levels, increments = operator_envelope(rates, env_levels, global_level, f)
                level += [int(x * 16) for x in levels]
                rate += [rate_word(x) for x in increments]

    def soft_limit(x):
        return 1.0 if x >= 3.0 else x * (27.0 + x * x) / (27.0 + 9.0 * x * x)

    soft_clip = [fixed(soft_limit(4.0 * i / 256), 30) for i in range(257)]
    return [
        ("Plaits' 6-op algorithms: 32 x 6 opcodes, OP6 first", 'u8', 'kSixOpAlgorithms', algorithms, 12),
        ("Plaits' 96 factory 6-op patches: algorithm, feedback, key syncs, LFO waveform", 'u32', 'kSixOpPatch', patch_words, 8),
        ("Their LFO: phase increment a 16-sample render, Q32", 'u32', 'kSixOpLfoRate', lfo_rate, 8),
        ("Its delay ramp's two increments a render, Q31", 'u32', 'kSixOpLfoDelay', lfo_delay, 8),
        ("Its amplitude depth (Q31) and pitch depth in octaves (Q29)", 'i32', 'kSixOpLfoDepth', lfo_depth, 8),
        ("The pitch envelope's 4 levels, octaves, Q24", 'i32', 'kSixOpPitchLevel', pitch_level, 8),
        ("Its 4 increments a sample, m / 2^s (mantissa, shift in the top byte)", 'u32', 'kSixOpPitchRate', pitch_rate, 8),
        ("Per operator: ratio mantissa (f0 * m >> shift), or a fixed increment, Q32", 'u32', 'kSixOpRatio', ratio, 8),
        ("Shift, fixed mode, rate scaling, AMS, velocity, headroom, curves", 'u32', 'kSixOpOperator', operator, 8),
        ("Keyboard scaling: break point, left depth, right depth", 'u32', 'kSixOpScaling', scaling, 8),
        ("The envelope's 4 levels in 1/16", 'u8', 'kSixOpLevel', level, 16),
        ("Its 4 increments a sample, m / 2^s", 'u32', 'kSixOpRate', rate, 8),
        ("fm::lut_cube_root, Q30", 'i32', 'kSixOpCubeRoot', [fixed(x, 30) for x in cube_root], 9),
        ("fm::lut_amp_mod_sensitivity, Q30", 'i32', 'kSixOpAmpModSensitivity', [fixed(x, 30) for x in ams], 4),
        ("SoftClip over 0..4 in 1/64 steps, Q30", 'i32', 'kSixOpSoftClip', soft_clip, 8),
    ]
