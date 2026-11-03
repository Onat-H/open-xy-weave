#pragma once
// Plaits' FM operators and how its algorithms chain them
// (plaits/dsp/fm/operator.h, algorithms.h and algorithms.cc), in fixed point.
#include "six_op_units.h"

namespace weave {
namespace six_op {
const unsigned kOperators = 6;
const unsigned kSize = 32;  // a voice renders two 16-sample chunks at once (staggered, as Plaits does)

// A sine operator: its phase, Q32, and its amplitude, Q27 (Plaits' 0..4).
struct Operator {
    u32 phase;
    i32 amplitude;
};

// Opcode fields (fm::Algorithms<6>, kSixOpAlgorithms): the buffer an
// operator writes, whether it adds to it, the buffer its phase modulation
// comes from (3: feedback) and whether its output is the feedback.
const u32 kDestination = 0x03, kAdditive = 0x04, kSource = 0x30, kFeedbackSource = 0x40;
const u32 kFeedbackDestination = 0x30;

// Plaits' SinePM: its sine table at phase + pm (cycles, Q26, the
// resolution SinePM keeps), interpolated with the phase's whole 23-bit
// fraction, as Plaits' float does; Q30.
inline i32 sine_pm26(u32 phase, i32 pm) {
    phase += static_cast<u32>(pm) * 64u;
    const u32 index = phase >> 23;
    const i32 a = kSine[index], b = kSine[index + 1];
    return a + mul(b - a, static_cast<i32>((phase & 0x7fffffu) << 8));
}

// Plaits' modulation sources: none, another buffer, or the output of
// operator source of the chain fed back (an index >= 0).
const int kNone = -1, kExternal = -2;

// Plaits' RenderOperators<n, source, additive>: n chained operators over a
// render, each phase modulating the next, the first by nothing, by a buffer
// or by the feedback (the mean of the feedback operator's last two outputs
// times 2^feedback / 256). Operator outputs are phase modulations in cycles
// and samples alike, Q26; each amplitude ramps to its target over the
// render. f: increments, Q32; a: amplitudes, Q27.
template <int n, int source, bool additive>
void render_operators(Operator* ops, const u32* f, const i32* a, i32* feedback, u32 amount, const i32* modulation,
                      i32* out) {
    u32 phase[n];
    i32 amplitude[n], increment[n];
    for (int i = 0; i < n; ++i) {
        phase[i] = ops[i].phase;
        amplitude[i] = ops[i].amplitude;
        increment[i] = (a[i] - amplitude[i]) >> 5;  // / kSize
    }
    i32 previous_0 = source >= 0 ? feedback[0] : 0, previous_1 = source >= 0 ? feedback[1] : 0;
    const u32 shift = 9 - amount;  // (previous_0 + previous_1) * 2^amount / 512
    for (unsigned s = 0; s < kSize; ++s) {
        i32 pm = 0;
        if (source >= 0) {
            pm = amount ? (previous_0 + previous_1) >> shift : 0;
        } else if (source == kExternal) {
            pm = modulation[s];
        }
        for (int i = 0; i < n; ++i) {
            phase[i] += f[i];
            pm = mul(sine_pm26(phase[i], pm), amplitude[i]);
            amplitude[i] += increment[i];
            if (i == source) {
                previous_1 = previous_0;
                previous_0 = pm;
            }
        }
        out[s] = additive ? out[s] + pm : pm;
    }
    for (int i = 0; i < n; ++i) {
        ops[i].phase = phase[i];
        ops[i].amplitude = amplitude[i];
    }
    if (source >= 0) {
        feedback[0] = previous_0;
        feedback[1] = previous_1;
    }
}

// One algorithm over a render, in Plaits' order (OP6 first), into buffer 0
// (added to), with buffers 1 and 2 for modulations. Plaits compiles each
// algorithm to renderers of single operators, except two feedback loops
// spanning several: OP6 to OP4 back to OP6 (algorithm 4) and OP6 to OP5
// back to OP6 (algorithm 6), each rendered as one chain.
inline void render_algorithm(u32 algorithm, Operator* ops, const u32* f, const i32* a, i32* feedback, u32 amount,
                             i32 (*buffers)[kSize]) {
    const opxy::u8* opcodes = kSixOpAlgorithms + algorithm * kOperators;
    for (unsigned i = 0; i < kOperators;) {
        const u32 opcode = opcodes[i];
        if ((opcode & (kSource | kFeedbackSource)) == kFeedbackDestination) {
            // A loop: the chain runs to the operator marked as its feedback source.
            unsigned n = 1;
            while (!(opcodes[i + n - 1] & kFeedbackSource)) ++n;
            i32* out = buffers[opcodes[i + n - 1] & kDestination];
            if (n == 3) render_operators<3, 2, true>(ops + i, f + i, a + i, feedback, amount, 0, out);
            else render_operators<2, 1, true>(ops + i, f + i, a + i, feedback, amount, 0, out);
            i += n;
            continue;
        }
        const u32 from = (opcode & kSource) >> 4;
        i32* out = buffers[opcode & kDestination];
        const i32* in = buffers[from == 3 ? 0 : from];
        const bool add = opcode & kAdditive;
        if (from == 0) {
            if (add) render_operators<1, kNone, true>(ops + i, f + i, a + i, feedback, amount, in, out);
            else render_operators<1, kNone, false>(ops + i, f + i, a + i, feedback, amount, in, out);
        } else if (from == 3) {
            if (add) render_operators<1, 0, true>(ops + i, f + i, a + i, feedback, amount, in, out);
            else render_operators<1, 0, false>(ops + i, f + i, a + i, feedback, amount, in, out);
        } else {
            if (add) render_operators<1, kExternal, true>(ops + i, f + i, a + i, feedback, amount, in, out);
            else render_operators<1, kExternal, false>(ops + i, f + i, a + i, feedback, amount, in, out);
        }
        ++i;
    }
}

// Whether an operator of an algorithm modulates another (TIMBRE brightens it).
inline bool is_modulator(u32 algorithm, unsigned op) { return kSixOpAlgorithms[algorithm * kOperators + op] & kDestination; }
}  // namespace six_op
}  // namespace weave
