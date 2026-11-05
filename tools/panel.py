# Generates machines/weave/panel.svg.fragment: one wave across the warp.
# Every element below the header carries the grey of a header column:
#   harmonic #646464  the warp's threads, which Harmonic spaces; display.cpp
#                     lights them from #1E1E1E to #969696 as the wave swings
#   morph    #CDCDCD  the wave, what Aux lets you hear: #646464 at rest, then
#                     #969696, #CDCDCD and white as a note strikes it
# Node numbers match display.cpp. From the repository root:
#   python tools/panel.py           write the fragment
#   python tools/panel.py --check   fail if it differs
import argparse
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / 'machines' / 'weave' / 'panel.svg.fragment'

HARMONIC, MORPH = '#646464', '#CDCDCD'
WAVE_LEFT, WAVE_RIGHT, WAVE_Y = 40, 440, 129
WAVE_SAMPLES = 63               # display samples across the wave, shared by the two halves
HALF_ORIGINS = (140, 340)       # each half is drawn at scale 2 about its origin
WARP, WARP_COUNT, WARP_TOP, WARP_LENGTH = 10, 34, 44, 170
# Palette: the wave at rest, quiet, sounding and struck (stroke widths at
# scale 2), then the threads from dark to lit.
WAVE_SHADES = [('#646464', 0.5), ('#969696', 0.6), (MORPH, 0.7), ('#FFFFFF', 1.1)]
THREAD_SHADES = ['#1E1E1E', '#282828', '#323232', '#464646', '#5A5A5A', '#6E6E6E', '#828282', '#969696']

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
         (65, 33, '#707070', 13), (185, 33, '#707070', 13), (305, 33, '#707070', 13), (425, 33, '#707070', 13),
         (65, 17.4, '#CBCBCB', 13)]  # the model's name on the edited row, too wide for its 20 px value


def number(v):
    text = f'{v:.4f}'.rstrip('0').rstrip('.')
    return '0' if text in ('-0', '') else text


def polygon(points):
    return 'M' + ' L'.join(f'{number(x)},{number(y)}' for x, y in points) + ' Z'


def node(i, d, x, y, fill, stroke, width):
    return (f'<path id="weave_node_{i}" transform="matrix(1 0 0 1 {number(x)} {number(y)})" d="{d}" '
            f'fill="{fill}" stroke="{stroke}" stroke-width="{number(width)}"/>')


def rect(x0, y0, x1, y1):
    return polygon([(x0, y0), (x1, y0), (x1, y1), (x0, y1)])


def wave_half(half):
    # A flat ribbon: 32 samples out along the top edge, back along the bottom.
    origin = HALF_ORIGINS[half]
    xs = [WAVE_LEFT + i * (WAVE_RIGHT - WAVE_LEFT) / (WAVE_SAMPLES - 1)
          for i in range(half * 31, half * 31 + 32)]
    top = [((x - origin) / 2, -0.3) for x in xs]
    bottom = [((x - origin) / 2, 0.3) for x in reversed(xs)]
    return (f'<path id="weave_node_{half}" transform="matrix(1 0 0 1 {origin} {WAVE_Y})" d="{polygon(top + bottom)}" '
            f'fill="none" stroke="{WAVE_SHADES[0][0]}" stroke-width="{number(WAVE_SHADES[0][1])}" stroke-linejoin="round"/>')


def generate():
    lines = ['<g id="weave_panel">', HEADER.rstrip('\n')]
    for i, (x, y, fill, size) in enumerate(TEXTS):
        lines.append(f'<text id="weave_text_{i}" transform="matrix(1 0 0 1 {number(x)} {number(y)})" fill="{fill}" '
                     f'font-family="UniversNextPro-Light" font-size="{size}px">-</text>')
    lines.append('<!-- Warp, harmonic #646464: 34 threads, paired for va. -->')
    for k in range(WARP_COUNT):
        lines.append(node(WARP + k, rect(-0.6, 0, 0.6, WARP_LENGTH), 40 + 25 * (k // 2), WARP_TOP,
                          THREAD_SHADES[0], THREAD_SHADES[0], 0.2))
    lines.append('<!-- The wave, morph #CDCDCD: two halves, each a thin ribbon drawn at scale 2. -->')
    lines.append(wave_half(0))
    lines.append(wave_half(1))
    lines.append('<!-- Palette: the wave (0-3) and the threads (4-11), parked off screen. -->')
    shades = [('#000000', stroke, width) for stroke, width in WAVE_SHADES] + [(grey, grey, 0.2) for grey in THREAD_SHADES]
    for i, (fill, stroke, width) in enumerate(shades):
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
