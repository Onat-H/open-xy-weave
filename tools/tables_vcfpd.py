# Tables for the VA-VCF and phase distortion engines (machines/weave/va_vcf.h,
# phase_distortion.h and vcfpd_*.h), appended by tools/tables.py:
#   vcf_soft_clip    stmlib's SoftClip, x (27 + x^2) / (27 + 9 x^2) within
#                    +-3 and 1 beyond, at x = i / 256 for 0 <= i <= 1024, Q30:
#                    read linearly, within 1.5e-6 of the function
#   vcf_reciprocal   1 / (1 + i / 256) for 0 <= i <= 256, Q30: a normalised
#                    mantissa's reciprocal, read linearly, within 4e-6, so the
#                    filters' per-sample coefficients need no division
#   pd_ratio         Plaits' lut_fm_frequency_quantizer (as float32), semitones
#                    in Q24: kFmRatio's Q16 is 1e-7 of a frequency off, which
#                    the phase distortion engine's steepest settings magnify
# The phase distortion engine reads Plaits' sine (kSine) from the shared tables.
import struct


def float32(x):
    return struct.unpack('f', struct.pack('f', x))[0]


def soft_clip(x):
    return 1.0 if x >= 3.0 else x * (27.0 + x * x) / (27.0 + 9.0 * x * x)


def tables(resources, upstream, helpers):
    clip = [int(round(soft_clip(i / 256.0) * (1 << 30))) for i in range(1025)]
    reciprocal = [int(round((1 << 30) / (1.0 + i / 256.0))) for i in range(257)]
    ratio = [int(round(float32(v) * (1 << 24))) for v in helpers.upstream_table(resources, 'lut_fm_frequency_quantizer')]
    return [
        ("Plaits' FM ratio quantizer, semitones Q24.", 'i32', 'kPdRatio', ratio, 8),
        ("stmlib's SoftClip at x = i / 256 over 0..4, Q30.", 'i32', 'kVcfSoftClip', clip, 8),
        ('1 / (1 + i / 256), Q30.', 'i32', 'kVcfReciprocal', reciprocal, 8),
    ]
