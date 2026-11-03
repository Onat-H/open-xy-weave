# Tables for Weave's wave terrain and chiptune engines (machines/weave/
# wave_terrain.h, chiptune.h), appended by tools/tables.py:
#   terrain_inverse   1 / (2 d) for d = 0.5 + i/256, 0 <= i <= 128, Q30: a
#                     linearly interpolated reciprocal (relative error below
#                     1.6e-5) for the divisions Plaits' terrains make per sample
INVERSE_INTERVALS = 128


def tables(resources, upstream, helpers):
    inverse = [int(round((1 << 29) / (0.5 + i / (2 * INVERSE_INTERVALS)))) for i in range(INVERSE_INTERVALS + 1)]
    return [
        ('1 / (2 d) for d = 0.5 + i/256, i = 0..128, Q30 (wave terrain divisions).',
         'i32', 'kTerrainInverse', inverse, 8),
    ]
