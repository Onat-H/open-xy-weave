# Weave

An Open-XY machine after [Mutable Instruments Plaits](https://pichenettes.github.io/mutable-instruments-documentation/modules/plaits/)
by Emilie Gillet, rebuilt in fixed point for the OP-XY: the Blackfin has no
floating-point unit, and Plaits computes in float. ID `weave`. The machine is
in [machines/weave](machines/weave); [tools](tools) holds the table generator
and the comparison with upstream Plaits, which the machine folder may not hold.

"Mutable Instruments" is a registered trademark. Weave is not affiliated with
or endorsed by Mutable Instruments or teenage engineering; the names are used only
to credit the original and to name the instrument it runs on.

## Models

All 24 of Plaits 1.2's models: its green bank, its red bank, then the orange
bank Plaits 1.2 added (Plaits itself lists that one first).

| Model | Plaits | Harmonic | Timbre | Morph | Aux |
| --- | --- | --- | --- | --- | --- |
| **va** | Pair of classic waveforms (virtual analog) | Detune between the two pairs: unison at 50, fifth, octave, two octaves either way | Square width, then sync | Saw: notch, triangle, saw; AUX waveshape | Two hard-synced waveshapes, swept by Timbre |
| **wshp** | Waveshaping oscillator | Waveshaper: inverse tan, inverse sine, linear, bump, double bump | Wavefolder gain | Slope symmetry | A sine through a second, asymmetric folder |
| **fm** | Two-operator FM | The modulator's ratio, in musical steps from an octave down to three up | Index | Feedback: on the modulator's frequency below 50, on its phase above | A sub-oscillator an octave down, modulated by the carrier |
| **grain** | Granular formant oscillator | The second grainlet's formant, two octaves either way; below 50 the carrier bleeds through | Formant frequency | Carrier shape | The Z oscillator: a formant above the note (Timbre), its mode (Harmonic), its contour (Morph) |
| **add** | Harmonic oscillator (additive, 24 partials) | Bumps rippling across the spectrum | The spectrum's peak | Its slope, from broad to a single partial | Eight organ drawbars: harmonics 1, 2, 3, 4, 6, 8, 10, 12 |
| **wtbl** | Wavetable oscillator (8 x 8 x 4 waves) | The bank, blended; above 50 the banks again in reverse, stepping from wave to wave | Row | Column | OUT quantized to 32 levels |
| **chord** | Chords (four notes) | The chord: octave, fifth, sus4, minor, m7, m9, m11, 69, M9, M7, major | Inversion and voicing, up to about three octaves | Organ registration, then voice by voice to wavetables | The root alone |
| **speech** | Vowel and speech synthesis | Formant synth, SAM, LPC vowels, then five LPC word banks | Register and formant shift | The phoneme, vowel or word a note says | The glottal excitation |
| **swarm** | Granular cloud (eight voices) | Spread of the voices' pitches, up to four octaves | Grain density | Grain size: from ever shorter grains to glides between random pitches | The voices as sines instead of saws |
| **noise** | Filtered noise | Filter: low-pass through band-pass to high-pass; AUX's second band-pass away from the first | Clock rate of the sample and hold | Resonance | Two resonant band-passes |
| **dust** | Particle noise | How far the band-passes stray from the note, up to four octaves | Density | Below 50 a diffusing reverb, above it the band-passes' resonance | The raw impulses |
| **string** | Inharmonic string (Karplus-Strong) | Non-linearity: a curved bridge below 25, dispersion above | Brightness | Damping; from about 94 it rings on | The excitation burst |
| **modal** | Modal resonator (24 modes) | Structure: partials compressed, harmonic, then stretched bells and plates | Brightness | Damping | The excitation impulse |
| **kick** | Analog bass drum | Attack FM, then self FM and drive | Tone | Decay | A synthetic bass drum |
| **snare** | Analog snare drum | Snappiness: the noise's share | Tone | Decay | A 909-style synthetic snare |
| **hihat** | Analog hi-hat | Clocked noise in place of metallic noise | Filter cutoff | Decay | A more metallic hat |
| **vcf** | Classic waveforms with filter | Resonance, none at 50, up to Q 48 at either end; a second stage below 65 | Cutoff, two octaves below the note to eight above | Saw, square, narrowing pulse; a sub-oscillator at either end | The first stage's high-pass |
| **pd** | Phase distortion | The modulator's ratio, in FM's musical steps | Depth | Asymmetry | Phase modulation by the free-running modulator |
| **6op 1**, **6op 2**, **6op 3** | Six-operator FM, Plaits' three factory banks | The patch, 32 a bank, from the next note as in Plaits | Brightness: every modulator's level, up to 12 dB either way | Envelope speed, 16 times faster to 16 times slower | The same as OUT |
| **terrain** | Wave terrain | The terrain: five formulas and three wavetable banks, blended | The path's radius | The path's centre | A sine phase-modulated by height and path |
| **strmach** | String machine | The chord, as chord's | Filters, and the ensemble (dry at 50) | Registration, saw 8' to square 8' | The other channel's notes |
| **chip** | Chiptune | The chord the arpeggio walks | The pattern: up, down, up and down or random, over one, two or four octaves | Square sync | An NES-style triangle bass |

Page 1: **Model**, **Harmonic**, **Timbre**, **Morph**. Pressing any encoder
switches to page 2, where **Aux** crossfades from Plaits' OUT (0) to its AUX
output (100) and **Eco**, in Harmonic's place and on by default, renders the
next notes at half the rate (Port fidelity); Timbre and Morph repeat. Defaults are Plaits' knobs at
noon on OUT. Each voice is one Plaits voice without its low-pass gate and
envelope: the OP-XY's envelope, filter and level follow.

Every note is Plaits with its TRIG input patched: the note's start is a
trigger, held while the note sounds, so the drums, string, modal and 6-op
strike or start their envelopes, speech says its word and chiptune steps its
arpeggio (one arpeggio a track, stepping from note to note). LEVEL is
unpatched, so accent is Plaits' 0.8. Each note restarts its engine with the
smoothed controls already at their values, as a running Plaits holds them.

## Screen

One wave across the warp, drawn by [tools/panel.py](tools/panel.py) and moved by
[display.cpp](machines/weave/display.cpp). The model's name stays at the header's
smaller 13 px on both pages, since names run to seven letters.

The wave is the sound: the selected model's own engine, run at 1/64 cycle per
sample and shaped as for a 55 Hz note, shows two cycles, OUT and AUX after
Plaits' gains and mixed as Aux mixes them.

| When | The wave |
| --- | --- |
| At rest | Flat and grey |
| A note | Rises at once, white and a quarter too high, easing out over 0.15 s |
| While the sound lasts | Its height follows the voices' level, so a patch or drum that dies away takes the wave with it though the key stays held; the engine runs on, so noise flickers, grains, chords and envelopes move, and a steady wave drifts along by about half a cycle a second |
| After the release | Falls to -30 dB in 0.6 s, or at once when stock stops the voice |
| A control turned or the model changed, with no sound | Stays flat |

Each voice stores its block's peak, one sample in four, per model, where the
screen reads it each frame. That level comes before the OP-XY's filter and
envelope, so the screen does not see a slow attack or a long release, and a note
held on another track with the same model can keep the wave up while a note is
held here. The height follows the square root of the level, so a quiet setting
shows smaller, but still shows its shape, and string and modal lie flat at Aux 100
once their excitation has passed.

The screen's engine renders 128 samples every 33 ms, about 11 times slower than
the sound, so it gives the wave's shape, not its timing: a slow 6op attack changes
shape later here than it sounds. If it falls silent while the voice still sounds,
it is struck again. With reduced motion the wave jumps: full at a note, flat at the
release, no accent, and it does not run on.

In the browser preview, audio and screen are separate instances and the level does
not reach the screen. There the height comes from the screen's engine: the wave
holds while the note does, falls in 0.3 s after it, and kick, snare, hihat and modal
die away by Morph, at times measured on the voice at note 60.

Only the warp's threads answer a control at rest, and they show Harmonic: va and grain double each thread as
their two oscillators part; wshp spaces the threads by the selected waveshaper's
curve; fm shows four threads per harmonic of its modulator's ratio; add gathers
them into bumps; wtbl shows eight threads per bank it reads, paired where the banks
step; the later models part their threads as va does. Each thread lights from
`#1E1E1E` to `#969696` where the wave swings past it. The wave's greys run from
Harmonic's `#646464` through Timbre's `#969696` and Morph's `#CDCDCD` to white. The
artwork is grayscale throughout, so the installer's grayscale option leaves it
unchanged.

The screen renders with engines of its own, kept off the GUI's stack (with
dust's diffuser, 17.5 KB). While the wave shows, that is two engine blocks every
33 ms, by calculation at most about 1% of the device's cycles. The benchmark leaves
out graphics, so this has not been measured.

## Develop

Keep the [SDK](https://github.com/etcetc000/open-xy) beside this repository as
`../open-xy`, at the commit `.github/workflows/machine.yml` pins. From this repository's root:

```sh
python ../open-xy/sdk.py test --machine machines/weave --cxx clang++
python ../open-xy/sdk.py preview --machine machines/weave --out ../previews/weave-001
python ../open-xy/tools/serve_harness.py --preview ../previews/weave-001
python ../open-xy/sdk.py toolchain fetch    # once: the SDK's pinned Blackfin compiler
python ../open-xy/sdk.py compile --machine machines/weave --out ../open-xy/local/weave-compile-001
```

On macOS, `--cxx "$(brew --prefix llvm)/bin/clang++"` (Homebrew `llvm` and `lld`).
`machines/weave/tests/sound.cpp` checks the declared peak, tuning within 5
cents, sound at every control corner, DC on the symmetric shapes,
deterministic restarts, model changes and extreme pitches;
`machines/weave/tests/display.cpp` checks valid frames and distinct outline
points at every control corner, the wave at rest, struck, held and released, the
drums' decay by Morph, the string's AUX, reduced motion, a track change, the wave
following a voice rendering beside it, and the warp.
`panel.svg.fragment`, `tables.h` and `tables.cpp` are generated: edit
`tools/panel.py` or `tools/tables.py`, then run them (`--check` verifies).
`tools/tables.py` holds the tables several engines share; each
`tools/tables_<group>.py` adds those of its engines (chords, speech, noise,
physical, drums, vcfpd, six_op, terrain_chip).

`tools/cycles` is a bench machine, not an instrument: built alone, installed and
run through `sdk.py profile benchmark`, each of its Kernels reads what one kind
of operation costs on the Blackfin (its `engine.cpp` says how to read them).

`compile` builds and links the OP-XY module, without firmware or a device. It
links no libgcc helpers (the SDK's macOS toolchain has none): Weave counts
leading zeros with `fixed.h`'s `clz32` (the Blackfin's SIGNBITS) and takes
64-bit products with `wide()` (the Q31 multiply's high word beside a 32-bit
low word), never `__builtin_clz`, a product of two 64-bit operands or a
64-bit shift by a variable count. `core.cpp` holds the engines' calls once:
the voice and the screen both run engines, and the SDK's linker refuses a
function that two objects define.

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
ramps settle; struck models (string, modal, the drums) from their first
sample too. `build.py models=13,14` compares only those models. Each output
is rendered alone, as a voice does with Aux at 0 or 100; `build.py together`
renders both at once, as Aux between them does. The
reference build changes three things, so both play the same frequencies: an
exact `SemitonesToRatio` in place of Plaits' steps of 1/256 semitone, a
44.1 kHz sample rate in place of 47,872 Hz, since Plaits' absolute pitches
(Grain's formant, FM's note-based taming, the filters) are in Hz, and the
LPC speech synth clocked at 8 kHz there as on the module. Upstream is driven
as Weave drives its engines: TRIG patched (a rising edge on the first render,
high after it), accent 0.8, stmlib's random generator seeded as it starts,
the 6-op models with their factory banks, speech's and chiptune's
voice-level settings as Plaits' Voice sets them.

Current results, signal to error of the waveforms' AC parts (the means differ
by at most 0.1% of full scale):

| Model | Signals | Worst | Median |
| --- | --- | --- | --- |
| va | 725 | 40.3 dB | 62.1 dB |
| va AUX at coincident sync | 275 | 22.9 dB | 57.0 dB |
| wshp | 1000 | 48.7 dB | 71.0 dB |
| fm | 680 | 44.1 dB | 79.4 dB |
| fm with chaotic feedback, as spectra | 320 | 41.6 dB | 70.6 dB |
| grain | 1000 | 41.3 dB | 68.8 dB |
| add | 1000 | 50.6 dB | 66.9 dB |
| wtbl | 500 | 46.3 dB | 67.9 dB |
| wtbl AUX, quantized | 500 | 29.8 dB | 45.9 dB |
| chord | 1000 | 47.7 dB | 65.4 dB |
| speech | 804 | 40.9 dB | 79.7 dB |
| speech with LPC pulse jitter | 98 | 26.9 dB | 60.7 dB |
| swarm | 998 | 50.5 dB | 80.1 dB |
| noise | 979 | 40.2 dB | 79.2 dB |
| swarm and noise after a float clock's step, as spectra | 23 | 26.3 dB | 37.8 dB |
| dust | 1000 | 46.3 dB | 142.8 dB |
| string | 1000 | 58.9 dB | 104.0 dB |
| modal | 1000 | 69.2 dB | 96.7 dB |
| kick | 1000 | 62.7 dB | 83.6 dB |
| snare | 1000 | 72.9 dB | 101.3 dB |
| hihat | 1000 | 54.7 dB | 95.1 dB |
| vcf | 960 | 42.7 dB | 65.2 dB |
| vcf AUX ringing at full resonance | 40 | 32.2 dB | 50.9 dB |
| pd | 600 | 49.1 dB | 77.7 dB |
| pd at deep modulation, as spectra | 400 | 42.6 dB | 73.2 dB |
| 6op 1 | 984 | 56.0 dB | 88.6 dB |
| 6op 2 | 914 | 40.7 dB | 89.4 dB |
| 6op 3 | 978 | 45.3 dB | 91.5 dB |
| 6op with chaotic feedback, as octave bands | 124 | 23.8 dB | 39.4 dB |
| terrain | 1000 | 59.5 dB | 86.5 dB |
| strmach | 1000 | 54.4 dB | 70.2 dB |
| chip | 1000 | 44.7 dB | 74.4 dB |

Every signal must reach 40 dB, except where upstream itself is that
sensitive; those are classified narrowly, each with its own measure:

- **Chaotic feedback.** FM at a high index (Timbre from 75) with strong
  feedback (Morph up to 25 or from 75) is chaotic: upstream a millionth
  sharper already differs from itself by 50 to 60 dB, and rounding grows the
  same way, so those signals are compared as magnitude spectra. A 6-op
  operator feeding back on itself is chaotic too. There a setting counts as
  chaotic only where upstream, a millionth sharper or with Timbre a millionth
  lower, falls below the limit against itself. Its spectra do not reproduce
  even against upstream itself, so it is held to 20 dB on octave-band
  spectra over five windows. One patch is classified without a probe:
  6op 2's B.DRM-SNAR from Timbre 75, whose fixed-pitch operator neither probe
  reaches.
- **Coincident sync.** At an exact integer sync ratio (Timbre 0, 50 and 100 on
  va's AUX, or both oscillators clamped at Plaits' maximum frequency) every
  slave wrap coincides with a reset. Whether Plaits band-limits that edge
  rests on float rounding. Weave always does, and its output there equals a
  sync a few millionths off the integer ratio: held to 20 dB.
- **Quantized AUX.** wtbl's AUX is OUT in 32 levels: a rounding near a level
  boundary flips a whole level. Held to 20 dB, and to one level at most.
- **LPC pulse jitter.** speech's LPC synth starts each glottal pulse on a 32nd
  of an LPC sample. A setting counts only where upstream a millionth sharper
  or flatter differs from itself by less than 40 dB. The port must come
  within 3 dB of that, and reach 20 dB.
- **Float clocks.** Plaits accumulates swarm's grain phases and noise's clock
  phases in float, which drifts by up to 1e-5 of a cycle over the window.
  Weave's do not drift. Now and then that moves a sample and hold's step by a
  sample, or a swarm voice's renormalisation. A signal that meets the limit
  for at least a quarter of the window, until then, is held to 20 dB as a
  spectrum.
- **Ringing and deep modulation.** At full resonance (Harmonic 0 or 100,
  Timbre 100), vcf's high-pass AUX is the filter's ringing alone. pd's phase
  gain at Timbre from 75 reaches 800 a cycle. In both, upstream's float drifts
  32 to 47 dB (vcf) and 31 to 40 dB (pd) from a double-precision rendering of
  the same code, about as far as the port is. vcf is held to 20 dB, pd to its
  spectra.

`build.py dump`/`osc`/`chaos` print single cases (see `compare.cpp`).

## Port fidelity

- Phases and frequencies are Q32 integers, waveforms Q29/Q30, amounts and
  gains Q31; polyBLEP residuals are stmlib's polynomials in integers. No
  division runs per sample: reciprocals are tables with Newton steps, or one
  division per chunk where a value changes.
- Plaits renders 12-sample blocks at 48 kHz; Weave renders four 16-sample
  chunks per 64-sample block at 44.1 kHz. Controls are prepared once per block
  (the OP-XY's parameters change per block) and interpolate per sample over a
  chunk, as Plaits interpolates over its block; Plaits' per-render smoothing
  runs per chunk. Frequencies are in cycles per sample; absolute pitches and
  times (formants, filters, the LPC clock, envelopes) keep Plaits' Hz and
  seconds.
- Each Weave voice is one note: a Plaits voice whose engine restarts at the
  note, with TRIG patched and its smoothed controls already settled. The
  engines that keep a second voice for overlapping notes (6-op, string)
  keep one; chiptune's arpeggio is the track's, stepped by every note.
  Plaits' unpatched (sustained) modes are not ported.
- Plaits' gains, its limiter for the models with a negative gain and its
  codec clip follow each engine, as Plaits' ChannelPostProcessor; OUT then
  crossfades to AUX. Output sits 6.8 dB below half scale, as Macro Osc's.
- Engine outputs saturate at Q29's +-4 where Plaits' floats exceed it (the
  lowest noise notes, particle's and chord's peaks): beyond the clip that
  follows.
- Edge positions use a cached reciprocal of the frequency instead of a
  division, except while the frequency moves by more than a sixteenth in a
  chunk. Pulse widths, and grain's carrier shape, bleed and Z mode, step
  toward their target over a block's four chunks; Plaits interpolates them
  per sample.
- Tables: Plaits' Hermite-interpolated wavefolders at 4,097 points, read
  linearly; its sine in Q30; integrated waves, speech's word banks (decoded),
  the 6-op banks' patch constants (precomputed in float as Plaits' setup
  does), soft clips and reciprocals, all generated by `tools/tables*.py`.
  Transposition is exact to about 1e-9, a frequency's MIDI note to about
  0.002 semitone.
- Where Plaits' float rounding decides an edge or a step (the hi-hat's square
  oscillators and noise clock, the 6-op envelopes' rates, the bass drum's
  decays), the port rounds those few quantities to float's 24 bits, in
  integers, so its edges land on Plaits' samples.
- Work that does not change the sound is skipped: fm's feedback terms without
  feedback, an unheard output where the other does not need it (its random
  draws jumped ahead), additive's update once its amplitudes settle and its
  drives while its controls rest,
  wavetable's eight-wave blend once its coordinates rest, modal's mode groups
  and the string once they have rung below -96 dB and -69 dB. Values that
  hold are kept rather than recomputed: chord's and strmach's registration and
  inversion, the saw gains and wave pair of an oscillator whose frequency and
  level rest, a swarm grain's pitch and rate until its next grain, the string's
  delay and damping filter while the note, Morph and Timbre hold. Dust's
  band-passes ring one after another, without the impulse path while a chunk
  has none. While no control moves, terrain runs a loop of its own for each pair
  of neighbouring terrains, and so do noise, vcf and the variable oscillators
  with their ramps held. vcf's sub oscillator only keeps its phase while Morph,
  within 0.2 to 0.8, keeps it silent. The drums, modal, the string, swarm, noise
  and dust skip a block's setup while the controls hold, and 6op an operator's
  rates and level bonus while the note and Morph do.
- Two skips differ from Plaits once a control moves mid-note. snare's upper
  modes, without gain below a Timbre of 2/3, ring only from the moment Timbre
  has passed it, so that raised after the strike they enter without its ring
  (31 dB at worst in a test, 35 ms after the strike). While AUX is unheard,
  noise's second clock keeps its phase and draws but not its held sample, so
  that Aux raised mid-note starts from an old sample, which rings out through
  its filter. With the control set from the note's start both match Plaits.
- **Eco** renders va, wshp, fm, grain, add, wtbl, chord, swarm, string, modal,
  vcf, pd, the three 6op banks, terrain, strmach and chip at 22.05 kHz: the
  models whose sound follows the note, or that scale their own times by the rate. The engine
  sees twice the note's frequency, two chunks fill a block, and a 6-point
  Lagrange interpolator, three samples late, doubles the rate (a 5 kHz tone's
  image 37 dB below it). That halves the engine's work. What still counts in
  Hz or samples follows the rate: fm's taming and grain's carrier shape stay
  on the note, grain's formants and 6op's fixed frequencies double, 6op's
  envelopes and LFO step twice as far, strmach's ensemble sweeps twice as
  fast over half the delay, and its filters step twice a sample; swarm's grains
  step twice a chunk, modal's resonance constant halves, and the string's burst
  keeps its power and its DC blocker its 20 Hz, whose pole shares in the decay.
  Below 4 kHz the octave bands stay within about 1 dB (6op, grain and swarm
  within 0.5 dB; modal up to 440 Hz); the highs above about 9 kHz are gone, and
  where an engine tames toward its own Nyquist (wshp's folder, add's top
  partials) it sounds darker. The string, up to 262 Hz, stays within about 1 dB
  below 2 kHz at most settings, and at its brightest is up to 4 dB darker there
  and 6 dB from 2 to 4 kHz. It applies from the next note below 2.76 kHz, for
  strmach, swarm and modal below 1.38 kHz, add below 689 Hz and the string below
  345 Hz. It is on by default and in every preset; Eco off renders exactly as
  before.
- Engine-specific choices, each checked by the comparison:
  - **add** gains below 16 bits are scaled up as a group, which keeps the
    spectrum's shape and settles at most 1.5 times faster. Levels ramp per
    sample only for a change above -60 dB in a chunk; a smaller one holds the
    ramp's middle. Partials above the highest that reaches -90 dB are left out.
  - **wshp:** Plaits' waveshaper wraps a slope overshooting 1.0 to its table's
    start, a full-scale click; Weave holds the table's end.
  - **fm** keeps Plaits' 4x oversampling and its 8-tap downsampler, computed
    through the taps' symmetry. While AUX is off, feedback is below about -130
    dB and the sidebands (Carson's rule with a margin) reach below 11 kHz, it
    computes one sample per output instead, at the downsampler's centre, through
    three taps fitted to its roll-off. The two paths hand over without a step.
  - **6op** precomputes its patches' constants into flash. It renders 32
    samples every other chunk as Plaits does, so the note sounds from its
    48th sample.
  - **string** keeps int16 delay lines, with the newest samples also in int32
    for short strings, and rounding that feeds its error back.
  - **dust** keeps Plaits' 16 KB diffuser buffer; it rests while its amount
    is 0, and a note clears it only once it diffuses.
  - **snare**'s synthetic one-poles run at Q26: their state reaches 10 times
    the input near Nyquist, where Plaits' floats need no headroom.
  - **speech** decodes its word banks when the tables are generated. It
    leaves out two trigger paths Plaits' Voice never reaches, and scans the
    vowels where Plaits reads past its phoneme table.

## CPU

Measured on an OP-XY with `sdk.py profile benchmark`: one voice of each model,
note 60, controls at 50, Aux at 0. Stock's whole-voice timer includes the
voice's filter and envelope, and 100% is its block budget of 580,352 cycles.
The full-rate column was measured before Eco and before later savings, so it
overstates chord and strmach most; Eco off renders the same samples:

| Model | Full rate | Eco | Model, without Eco | Full rate |
| --- | --- | --- | --- | --- |
| terrain | 10.0% | 6.3% | hihat | 5.7% |
| add | 8.3% | 5.7% | dust | 5.4% |
| 6op 1, 2, 3 | 7.5-7.6% | 5.3-5.5% | kick | 5.3% |
| chord | 13.0% | 5.2% | snare | 4.0% |
| swarm | 6.0% | 5.0% | speech | 3.6% |
| strmach | 9.3% | 4.8% | noise | 3.6% |
| vcf | 8.7% | 4.8% | | |
| pd | 6.2% | 4.8% | | |
| grain | 5.9% | 4.5% | | |
| string | 6.2% | 4.2% | | |
| modal | 5.4% | 4.1% | | |
| va | 4.6% | 3.8% | | |
| wshp | 4.5% | 3.5% | | |
| fm | 3.3% | 3.1% | | |
| chip | 3.0% | 2.7% | | |
| wtbl | 2.9% | 2.7% | | |

The SDK recommends at most 3.5%; on the same run stock's Simple is 1.6%, fm2op
at most 3.3%, Karplus at most 3.4% and Macro Osc at most 4.1%. fm's 3.3% holds
only without oversampling (see Port fidelity); oversampled, as with feedback,
it was 8.3%. Aux between 0 and 100 renders both outputs: va goes from 3.8% to
about 5.7%. The run moves each control from these defaults on va alone, so
other models' other settings are not measured, nor is polyphony. On the device,
Eco keeps several voices stable beside a playing track. Three runs of one
build agree to within 0.05, but a figure can move by several tenths between builds
without its model's code changing: hihat has measured from 5.5% to 6.4%, so a small
change between two builds proves little.
The figures are block means, so they do not show the work of a note's start.

`sdk.py test`'s host estimate, about 41,000 instructions, understates the
device: fm's estimate was about 18,000 where the device measured 48,000 cycles.
`tools/reference/timing.cpp` times one voice block per model on the host. Use it
only to compare one engine before and after a change, and check on the device.

Memory: a voice is 948 bytes. The SDK clears a voice's storage at every note
start, so the three engines with long delay lines (dust, string and strmach;
16.7 KB with dust's diffuser buffer, as in Plaits) are not in it: `Shared` holds
nine, and a voice whose model uses one borrows it until its note ends or its
model changes. A voice capacity of 8 keeps one track's notes in their own
voices, and a further note takes the oldest with stock's fade: voices and
engines take about 159 KB of the 2032 KB that all installed machines share. The
compiled module holds 433 KiB of it: 250 KiB of code and tables, 183 KiB of
state. The audio callback's deepest path takes about 2.1 KB of stack (dust's
render below the engine call); the compile report's 152 bytes leave out the
engines the call reaches through a register.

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
