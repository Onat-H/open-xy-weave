# Generates machines/weave/panel.svg.fragment: the loom. Every element below
# the header carries the grey of the header column whose control moves it:
#   model    #323232  the frame: its top beam flat (va), arched (wshp), doubled
#                     (fm) or toothed (grain)
#   harmonic #646464  the warp threads and the marks where they pass over the weft
#   timbre   #969696  the shuttle and its pull arcs
#   morph    #CDCDCD  the weft: OUT as a thread, AUX as beads; the fabric rows
# Node numbers match display.cpp. From the repository root:
#   python tools/panel.py           write the fragment
#   python tools/panel.py --check   fail if it differs
import argparse
import math
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / 'machines' / 'weave' / 'panel.svg.fragment'

MODEL, HARMONIC, TIMBRE, MORPH = '#323232', '#646464', '#969696', '#CDCDCD'
POINTS = 64                     # per mutable outline
THREAD_LEFT, THREAD_RIGHT, THREAD_Y = 40, 360, 112
THREAD_SAMPLES = 63             # display samples across the weft, shared by the two halves
HALF_ORIGINS = (120, 280)       # each half is drawn at scale 2 about its origin
WARP, FABRIC, BEADS, OVER, SHUTTLE = 15, 49, 56, 88, 96
SHUTTLE_X = 398

HEADER = '''<!-- SDK two-page header: keep this block before machine artwork below y=38. -->
<path d="M0,0 L480,0 L480,38 L0,38 Z" fill="#000000"/>
<path id="weave_node_2" transform="matrix(1 0 0 1 0 0)" d="M0,0 L60,0 L60,20 L0,20 Z" fill="#000000" stroke="#000000" stroke-width="0.5"/>
<path id="weave_node_3" transform="matrix(1 0 0 1 60 0)" d="M0,0 L60,0 L60,20 L0,20 Z" fill="#323232" stroke="#323232" stroke-width="0.5"/>
<path id="weave_node_4" transform="matrix(1 0 0 1 120 0)" d="M0,0 L60,0 L60,20 L0,20 Z" fill="#4B4B4B" stroke="#4B4B4B" stroke-width="0.5"/>
<path id="weave_node_5" transform="matrix(1 0 0 1 180 0)" d="M0,0 L60,0 L60,20 L0,20 Z" fill="#646464" stroke="#646464" stroke-width="0.5"/>
<path id="weave_node_6" transform="matrix(1 0 0 1 240 0)" d="M0,0 L60,0 L60,20 L0,20 Z" fill="#7D7D7D" stroke="#7D7D7D" stroke-width="0.5"/>
<path id="weave_node_7" transform="matrix(1 0 0 1 300 0)" d="M0,0 L60,0 L60,20 L0,20 Z" fill="#969696" stroke="#969696" stroke-width="0.5"/>
<path id="weave_node_8" transform="matrix(1 0 0 1 360 0)" d="M0,0 L60,0 L60,20 L0,20 Z" fill="#AFAFAF" stroke="#AFAFAF" stroke-width="0.5"/>
<path id="weave_node_9" transform="matrix(1 0 0 1 420 0)" d="M0,0 L60,0 L60,20 L0,20 Z" fill="#CDCDCD" stroke="#CDCDCD" stroke-width="0.5"/>
'''
TEXTS = [(5, 10, '#CBCBCB', 10), (125, 10, '#CBCBCB', 10), (245, 10, '#000000', 10), (365, 10, '#000000', 10),
         (65, 17.4, '#CBCBCB', 20), (185, 17.4, '#CBCBCB', 20), (305, 17.4, '#000000', 20), (425, 17.4, '#000000', 20),
         (5, 33, '#5A5A5A', 10), (125, 33, '#5A5A5A', 10), (245, 33, '#5A5A5A', 10), (365, 33, '#5A5A5A', 10),
         (65, 33, '#707070', 13), (185, 33, '#707070', 13), (305, 33, '#707070', 13), (425, 33, '#707070', 13)]


def number(v):
    text = f'{v:.4f}'.rstrip('0').rstrip('.')
    return '0' if text in ('-0', '') else text


def polygon(points):
    return 'M' + ' L'.join(f'{number(x)},{number(y)}' for x, y in points) + ' Z'


def node(i, d, x, y, fill, stroke, width):
    return (f'<path id="weave_node_{i}" transform="matrix(1 0 0 1 {number(x)} {number(y)})" d="{d}" '
            f'fill="{fill}" stroke="{stroke}" stroke-width="{number(width)}"/>')


def circle(i, x, y, cx, cy, r, fill, stroke, width):
    return (f'<circle id="weave_node_{i}" transform="matrix(1 0 0 1 {number(x)} {number(y)})" cx="{number(cx)}" '
            f'cy="{number(cy)}" r="{number(r)}" fill="{fill}" stroke="{stroke}" stroke-width="{number(width)}"/>')


def rect(x0, y0, x1, y1):
    return polygon([(x0, y0), (x1, y0), (x1, y1), (x0, y1)])


def cubic(p0, p1, p2, p3, steps):
    return [tuple((1 - t) ** 3 * a + 3 * (1 - t) ** 2 * t * b + 3 * (1 - t) * t * t * c + t ** 3 * d
                  for a, b, c, d in zip(p0, p1, p2, p3)) for t in (k / steps for k in range(steps))]


def quadratic(p0, p1, p2, steps):
    return [tuple((1 - t) ** 2 * a + 2 * (1 - t) * t * b + t * t * c for a, b, c in zip(p0, p1, p2))
            for t in (k / steps for k in range(steps + 1))]


def thread_half(half):
    # A flat ribbon: 32 samples out along the top edge, back along the bottom.
    origin = HALF_ORIGINS[half]
    xs = [THREAD_LEFT + i * (THREAD_RIGHT - THREAD_LEFT) / (THREAD_SAMPLES - 1)
          for i in range(half * 31, half * 31 + 32)]
    top = [((x - origin) / 2, -0.3) for x in xs]
    bottom = [((x - origin) / 2, 0.3) for x in reversed(xs)]
    return (f'<path id="weave_node_{half}" transform="matrix(1 0 0 1 {origin} {THREAD_Y})" d="{polygon(top + bottom)}" '
            f'fill="none" stroke="{MORPH}" stroke-width="1.3" stroke-linejoin="round"/>')


def generate():
    lines = ['<g id="weave_panel">', HEADER.rstrip('\n')]
    for i, (x, y, fill, size) in enumerate(TEXTS):
        lines.append(f'<text id="weave_text_{i}" transform="matrix(1 0 0 1 {number(x)} {number(y)})" fill="{fill}" '
                     f'font-family="UniversNextPro-Light" font-size="{size}px">-</text>')
    lines.append('<!-- Frame, model #323232: flat beam (va) or arch (wshp), cloth beam, posts. -->')
    lines.append(node(10, rect(0, 0, 440, 6), 20, 44, MODEL, MODEL, 0.5))
    arch = [(x, 12 - 12 * math.sin(math.pi * x / 440)) for x in range(0, 441, 40)]
    lines.append(node(11, polygon(arch + [(x, y + 6) for x, y in reversed(arch)]), 20, 44, MODEL, MODEL, 0.5))
    lines.append(node(12, rect(0, 0, 440, 6), 20, 178, MODEL, MODEL, 0.5))
    lines.append(node(13, rect(0, 0, 5, 136), 20, 48, MODEL, MODEL, 0.5))
    lines.append(node(14, rect(0, 0, 5, 136), 455, 48, MODEL, MODEL, 0.5))
    lines.append(node(107, rect(0, 0, 440, 2.6), 20, 44, MODEL, MODEL, 0.5))
    lines.append(node(108, rect(0, 0, 440, 2.6), 20, 49.4, MODEL, MODEL, 0.5))
    # A beam with 44 teeth hanging 5 px below it, one every 10 px.
    comb = [(0, 0), (440, 0), (440, 4)]
    for x in range(440, 0, -10):
        comb += [(x - 5, 9), (x - 10, 4)]
    lines.append(node(109, polygon(comb), 20, 44, MODEL, MODEL, 0.5))
    lines.append('<!-- Warp, harmonic #646464: 34 threads, paired for va. -->')
    for k in range(34):
        lines.append(node(WARP + k, rect(-0.6, 0, 0.6, 128), 40 + 25 * (k // 2), 50, HARMONIC, HARMONIC, 0.2))
    lines.append('<!-- Fabric, morph #CDCDCD and harmonic #646464: one row per note. -->')
    for k in range(7):
        tone = MORPH if k % 2 == 0 else HARMONIC
        lines.append(node(FABRIC + k, rect(0, -1.3, 430, 1.3), 25, 189 + 4 * k, tone, tone, 0.2))
    lines.append('<!-- AUX, morph #CDCDCD: 32 beads along its wave. -->')
    for j in range(32):
        x = THREAD_LEFT + j * (THREAD_RIGHT - THREAD_LEFT) / 31
        lines.append(circle(BEADS + j, x, THREAD_Y, 0, 0, 1.5, MORPH, MORPH, 0.4))
    lines.append('<!-- OUT, morph #CDCDCD: the weft in two halves, each a thin ribbon drawn at scale 2. -->')
    lines.append(thread_half(0))
    lines.append(thread_half(1))
    lines.append('<!-- Where the warp passes over the weft, harmonic #646464. -->')
    for k in range(8):
        lines.append(node(OVER + k, rect(-0.9, -6, 0.9, 6), 62 + 50 * k, THREAD_Y, HARMONIC, '#000000', 0.8))
    lines.append('<!-- Shuttle, timbre #969696: every part is placed at the shuttle centre. -->')
    body = cubic((-38, 0), (-22, -14), (22, -14), (38, 0), 8) + cubic((38, 0), (22, 14), (-22, 14), (-38, 0), 8)
    lines.append(node(SHUTTLE, polygon(body), SHUTTLE_X, THREAD_Y, TIMBRE, '#000000', 1.2))
    slot = [(-15, -2.5), (-12, -5.5), (12, -5.5), (15, -2.5), (15, 2.5), (12, 5.5), (-12, 5.5), (-15, 2.5)]
    lines.append(node(SHUTTLE + 1, polygon(slot), SHUTTLE_X, THREAD_Y, '#141414', '#141414', 0.3))
    bobbin = [(-11, -1.5), (-9, -3.5), (9, -3.5), (11, -1.5), (11, 1.5), (9, 3.5), (-9, 3.5), (-11, 1.5)]
    lines.append(node(SHUTTLE + 2, polygon(bobbin), SHUTTLE_X, THREAD_Y, '#F4F4F4', '#F4F4F4', 0.3))
    for k, x in enumerate((-6, 0, 6)):
        lines.append(node(SHUTTLE + 3 + k, rect(x - 0.8, -3.5, x + 0.8, 3.5), SHUTTLE_X, THREAD_Y, MODEL, MODEL, 0.2))
    lines.append(circle(SHUTTLE + 6, SHUTTLE_X, THREAD_Y, 25, -3, 2.6, '#141414', '#141414', 0.2))
    lines.append(circle(SHUTTLE + 7, SHUTTLE_X, THREAD_Y, 25.8, -3.8, 0.8, '#FFFFFF', '#FFFFFF', 0.1))
    for k in range(3):
        x0, half, bulge = 44 + 6 * k, 6 + 2 * k, 4 + k
        outer = quadratic((x0, -half), (x0 + 2 * bulge, 0), (x0, half), 6)
        inner = quadratic((x0, half), (x0 + 2 * bulge - 2.8, 0), (x0, -half), 6)[1:-1]
        lines.append(node(SHUTTLE + 8 + k, polygon(outer + inner), SHUTTLE_X, THREAD_Y, TIMBRE, TIMBRE, 0.3))
    lines.append('<!-- Palette: the weft heard (0, 2) and the weft not heard (1, 3), parked off screen. -->')
    for i, (fill, stroke, width) in enumerate([(MORPH, MORPH, 1.3), ('#000000', MORPH, 0.45),
                                               (MORPH, MORPH, 0.4), ('#000000', MORPH, 0.8)]):
        lines.append(f'<circle id="weave_palette_{i}" transform="matrix(1 0 0 1 640 300)" cx="0" cy="0" r="1" '
                     f'fill="{fill}" stroke="{stroke}" stroke-width="{number(width)}"/>')
    lines.append('</g>')
    return '\n'.join(lines) + '\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true', help='fail if panel.svg.fragment differs from the generator')
    args = parser.parse_args()
    text = generate()
    if args.check:
        if OUTPUT.read_text(encoding='utf-8') != text:
            sys.exit(f'{OUTPUT} is stale: run python tools/panel.py')
        print(f'{OUTPUT} matches the generator')
        return
    OUTPUT.write_text(text, encoding='utf-8', newline='\n')
    print(f'Wrote {OUTPUT}')


if __name__ == '__main__':
    main()
