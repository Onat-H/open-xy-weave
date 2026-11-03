# Weave

An Open-XY machine after [Mutable Instruments Plaits](https://pichenettes.github.io/mutable-instruments-documentation/modules/plaits/)
by Emilie Gillet, rebuilt in fixed point for the OP-XY: the Blackfin has no
floating-point unit, and Plaits computes in float. ID `weave`. The machine is
in [machines/weave](machines/weave); [tools](tools) holds the table generator
and the comparison with upstream Plaits, which the machine folder may not hold.

"Mutable Instruments" is a registered trademark. Weave is not affiliated with
or endorsed by Mutable Instruments; the name is used only to credit the original.

## Models

So far two of Plaits' 24 models:

| Model | Plaits | Harmonic | Timbre | Morph | Aux |
| --- | --- | --- | --- | --- | --- |
| **va** | Pair of classic waveforms (virtual analog) | Detune between the two pairs: unison at 50, fifth, octave, two octaves either way | Square width, then sync | Saw: notch, triangle, saw; AUX waveshape | Two hard-synced waveshapes, swept by Timbre |
| **wshp** | Waveshaping oscillator | Waveshaper: inverse tan, inverse sine, linear, bump, double bump | Wavefolder gain | Slope symmetry | A sine through a second, asymmetric folder |

Page 1: **Model**, **Harmonic**, **Timbre**, **Morph**. Pressing any encoder
switches to page 2, where **Aux** crossfades from Plaits' OUT (0) to its AUX
output (100); Harmonic, Timbre and Morph repeat. Defaults are Plaits' knobs at
noon on OUT. Each voice is one Plaits voice without its low-pass gate and
envelope: the OP-XY's envelope, filter and level follow. The Model control's
numbering changes as models are added, until the set is complete.

## Screen

A loom, drawn by [tools/panel.py](tools/panel.py) and moved by
[display.cpp](machines/weave/display.cpp). Each element carries the grey of the
header column whose control moves it, as stock OP-XY pages do:

| Column | Grey | Element |
| --- | --- | --- |
| model | `#323232` | The frame: a flat beam for va, an arch for wshp |
| harmonic | `#646464` | The warp: va doubles each thread as the detune grows; wshp spaces the threads by the selected waveshaper's curve |
| timbre | `#969696` | The shuttle, with one to three pull arcs as Timbre rises |
| morph | `#CDCDCD` | The weft: OUT as a thread, AUX as beads, and the fabric |

The weft is the sound: whenever a control changes, the display renders the
selected model's own engine at 1/64 cycle per sample, shaped as for a 55 Hz
note, and shows two cycles. The output Aux lets you hear is drawn bold (thread)
or filled (beads); the other thin or hollow. A note sends the shuttle across
in 0.15 s, an exponential ease-out that weaves the wave in behind it, and adds a
row of fabric; with reduced motion the shuttle stays at rest. The artwork is
grayscale throughout, so the installer's grayscale option leaves it unchanged.

## Develop

Keep the [SDK](https://github.com/etcetc000/open-xy) beside this repository as
`../open-xy`, on `staging`. From this repository's root:

```sh
python ../open-xy/sdk.py test --machine machines/weave --cxx clang++
python ../open-xy/sdk.py preview --machine machines/weave --out ../previews/weave-001
python ../open-xy/tools/serve_harness.py --preview ../previews/weave-001
```

On macOS, `--cxx "$(brew --prefix llvm)/bin/clang++"` (Homebrew `llvm` and `lld`).
`machines/weave/tests/sound.cpp` checks the declared peak, tuning within 5
cents, sound at every control corner, DC on the symmetric shapes,
deterministic restarts, model changes and extreme pitches;
`machines/weave/tests/display.cpp` checks valid frames and distinct outline
points at every control corner, the shuttle's run, fabric rows, reduced motion,
the pull arcs, the frame per model, the warp and which output is heard.
`panel.svg.fragment`, `tables.h` and `tables.cpp` are generated: edit
`tools/panel.py` or `tools/tables.py`, then run them (`--check` verifies).

### Comparison with upstream Plaits

```sh
python tools/reference/upstream.py      # pinned eurorack and stmlib into local/upstream
python tools/reference/build.py         # builds both, compares, exits 1 on failure
python tools/tables.py --check          # machines/weave/tables.h and tables.cpp match their generator
python tools/panel.py --check           # machines/weave/panel.svg.fragment matches its generator
```

`build.py` compiles upstream Plaits' engines (float) and Weave's (fixed point)
and renders both over 4 notes (55 Hz to 3.5 kHz) and every Harmonic, Timbre
and Morph at 0, 0.25, 0.5, 0.75 and 1, sample by sample after the parameter
ramps settle. Upstream's pitch steps of 1/256 semitone are replaced by an exact
`SemitonesToRatio` in the reference build, so both play the same frequencies.
Current results, signal to error:

| Model | Signals | Worst | Median |
| --- | --- | --- | --- |
| va | 725 | 40.6 dB | 63.6 dB |
| va AUX at coincident sync | 275 | 23.0 dB | 58.3 dB |
| wshp | 1000 | 41.3 dB | 69.4 dB |

At an exact integer sync ratio (Timbre 0, 50 and 100 on va's AUX, or both
oscillators clamped at Plaits' maximum frequency) every slave wrap coincides
with a reset. Whether Plaits band-limits that edge rests on float rounding;
Weave always does, and its output there equals a sync a few millionths
off the integer ratio. `build.py dump`/`osc` print single cases (see
`compare.cpp`).

## Port fidelity

- Phases and frequencies are Q32 integers, waveforms Q29/Q30, amounts and
  gains Q31; polyBLEP residuals are stmlib's polynomials in integers.
- Plaits renders 12-sample blocks at 48 kHz; Weave renders four 16-sample
  chunks per 64-sample block at 44.1 kHz. Controls are prepared once per block
  (the OP-XY's parameters change per block) and interpolate per sample over a
  chunk, as Plaits interpolates over its block. These two models have no
  sample-rate-dependent constants: frequencies are in cycles per sample.
- Pulse widths step toward their target over a block's four chunks, so their
  reciprocals are computed only when they move; Plaits interpolates them per
  sample.
- Edge positions use a cached reciprocal of the frequency instead of a
  division, except while the frequency moves by more than a sixteenth in a
  chunk.
- Plaits' Hermite-interpolated wavefolders are tabulated at 4,097 points and
  read linearly; its sine at 513. Transposition is exact to about 1e-9.
- Plaits' waveshaper wraps a slope overshooting 1.0 to its table's start, a
  full-scale click; Weave holds the table's end.
- The output of each channel is clipped as Plaits' codec clips it, then OUT
  crossfades to AUX. Output sits 6.8 dB below half scale, as Macro Osc's.

## CPU

`sdk.py test` estimates about 14,000 Blackfin instructions per voice block at
its heaviest single control (aim: 15,000). With Aux at 0 or 100 only the heard
output is computed; between them both are, and va at Timbre 100 then estimates
about 18,000. The estimate is host-timed, not measured on the device; the
[hardware profiling](https://github.com/etcetc000/open-xy/blob/staging/docs/profiling.md)
readout is still pending.

## Hardware and publication

Follow the SDK's [firmware build guide](https://github.com/etcetc000/open-xy/blob/staging/docs/build.md)
and [hardware profiling workflow](https://github.com/etcetc000/open-xy/blob/staging/docs/profiling.md).
Keep firmware and stock content outside every checkout. For the builder,
follow [catalog submission](https://github.com/etcetc000/open-xy/blob/staging/docs/catalog.md#submit-a-machine);
every entry needs a hardware CPU record tied to its pinned commit.

## Licence

MIT ([LICENSE](LICENSE)). Weave's DSP follows Plaits and its tables are
generated from Plaits' resources, under Plaits' MIT notice
([machines/weave/vendor/LICENSE](machines/weave/vendor/LICENSE),
[provenance](machines/weave/vendor/README.md)).
