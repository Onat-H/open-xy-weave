# Provenance

Weave follows [pichenettes/eurorack](https://github.com/pichenettes/eurorack)
at `f4cfa7697095a28d292bff758beb51deb49b5a86` (Plaits 1.2) and
[pichenettes/stmlib](https://github.com/pichenettes/stmlib) at
`d18def816c51d1da0c108236928b2bbd25c17481`, MIT ([LICENSE](LICENSE), Emilie
Gillet). No upstream file is copied: the oscillators and engines are rewritten
in fixed point, and `tables.h` is generated from Plaits' `resources.cc` by
`tools/tables.py`.

| Weave | Plaits |
| --- | --- |
| `oscillators.h` `SlopeOscillator` | `dsp/oscillator/oscillator.h`, `OSCILLATOR_SHAPE_SLOPE` |
| `oscillators.h` `VariableShapeOscillator` | `dsp/oscillator/variable_shape_oscillator.h`, with sync |
| `oscillators.h` `VariableSawOscillator` | `dsp/oscillator/variable_saw_oscillator.h` |
| `engines.h` `VirtualAnalogEngine` | `dsp/engine/virtual_analog_engine.cc`, `VA_VARIANT 2` |
| `engines.h` `WaveshapingEngine` | `dsp/engine/waveshaping_engine.cc` |
| `fixed.h` BLEP residuals | `stmlib/dsp/polyblep.h` |
| `tables.h` | `resources.cc`: `lut_sine`, `lut_fold`, `lut_fold_2`, `lut_ws_*` |
