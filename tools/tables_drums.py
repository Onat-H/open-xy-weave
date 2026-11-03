# Tables of Weave's drum models (machines/weave/bass_drum.h, snare_drum.h,
# hi_hat.h and their drums_dsp.h), appended to machines/weave/tables.h and
# tables.cpp by tools/tables.py (see the protocol at its top). Both are
# shared by the three drum models.


def tables(resources, upstream, helpers):
    # drums_dsp.h's division-free reciprocal: 1 / (2d) at the middle of each
    # 256th of d in [0.5, 1), Q16. The middle's value is within 2^-9 of the
    # whole interval's, so one Newton step leaves about 2^-18.
    seeds = [min(65535, round(65536 / (2 * (0.5 + (i + 0.5) / 512)))) for i in range(256)]
    # stmlib's SoftLimit, x (27 + x^2) / (27 + 9 x^2), over x in 0..3 (where
    # SoftClip holds it at 1) at 257 points, Q31; read linearly, within 1e-5.
    soft_limit = [min((1 << 31) - 1, round(x * (27 + x * x) / (27 + 9 * x * x) * (1 << 31)))
                  for x in (3 * i / 256 for i in range(257))]
    return [("The drums' reciprocal seeds: 1 / (2d) at the middle of each 256th of d in [0.5, 1), Q16",
             'u16', 'kBassDrumInverse', seeds, 16),
            ("stmlib's SoftLimit over 0..3 at 257 points, Q31 (the bass drum's overdrive, the snare's shell)",
             'i32', 'kBassDrumSoftLimit', soft_limit, 8)]
