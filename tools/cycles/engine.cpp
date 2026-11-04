// A bench, not an instrument: each Kernel runs one kind of operation a fixed
// number of times a block, so `sdk.py profile benchmark` reads what it costs
// on the Blackfin (README, Develop). One percent is 5,804 cycles; subtract
// base, then divide by the kernel's count:
//   add, mul, index, table, stack, voice, big, write, member, local, loop,
//   lfsr, even, rare: 2048; code 256 and code 2048: 2048;
//   sine, poly, call, wide: 512; divide: 128; sum voice and sum stack: 64 sums
//   of 24 partials.
#include "core.h"
#include <opxy/q31.hpp>

namespace cycles {
using opxy::i32;
using opxy::i64;
using opxy::u32;
typedef __UINT64_TYPE__ u64;

const u32 kMany = 2048, kSome = 512, kFew = 128;
const i32 kFactor = 1717986918;  // 0.8, Q31
const i32 kTable[513] = {
#include "sine_table.inc"
};

inline i32 mul(i32 a, i32 b) { return opxy::q31::multiply(a, b); }
inline i32 sine(u32 phase) {
    const u32 index = phase >> 23;
    const i32 a = kTable[index], b = kTable[index + 1];
    return a + mul(b - a, static_cast<i32>(((phase >> 7) & 0xffffu) << 15));
}
// A fifth-order odd polynomial on the folded phase: no table.
inline i32 poly(u32 phase) {
    const i32 s = static_cast<i32>(phase), t = s ^ (s >> 31);
    const i32 t2 = mul(t, t);
    return mul(t, mul(t2, mul(t2, 171798692) - 1073741824) + 1686629713);
}
inline i64 wide(i32 a, i32 b) {
    const i32 q = mul(a, b);
    const u32 low = static_cast<u32>(a) * static_cast<u32>(b);
    const i32 high = (q >> 1) + ((q ^ static_cast<i32>(low >> 31)) & 1);
    return static_cast<i64>(static_cast<u64>(static_cast<u32>(high)) << 32 | low);
}
inline i32 partial_sum(const i32* level, i32 x) {
    i32 b1 = 0, b2 = 0;
    for (int k = 23; k >= 0; --k) {
        const i32 b = level[k] + mul(x, b1) * 2 - b2;
        b2 = b1;
        b1 = b;
    }
    return b1;
}

__attribute__((noinline)) u32 k_add(u32 x) {
    for (u32 n = 0; n < kMany; ++n) x = (x + 2654435769u) ^ n;
    return x;
}
__attribute__((noinline)) u32 k_mul(u32 x) {
    for (u32 n = 0; n < kMany; ++n) x = static_cast<u32>(mul(static_cast<i32>(x), kFactor)) + n;
    return x;
}
__attribute__((noinline)) u32 k_index(u32 x) {
    u32 at = x & 255;
    for (u32 n = 0; n < kMany; ++n) {
        at = (at + 37) & 255;
        x += at;
    }
    return x;
}
__attribute__((noinline)) u32 k_table(u32 x) {
    u32 at = x & 255;
    for (u32 n = 0; n < kMany; ++n) {
        at = (at + 37) & 255;
        x += static_cast<u32>(kTable[at]);
    }
    return x;
}
__attribute__((noinline)) u32 k_stack(u32 x) {
    i32 a[256];
    for (u32 n = 0; n < 256; ++n) a[n] = static_cast<i32>(x + n);
    u32 at = x & 255;
    for (u32 n = 0; n < kMany; ++n) {
        at = (at + 37) & 255;
        x += static_cast<u32>(a[at]);
    }
    return x;
}
__attribute__((noinline)) u32 k_voice(Voice& v, u32 x) {
    u32 at = x & 255;
    for (u32 n = 0; n < kMany; ++n) {
        at = (at + 37) & 255;
        x += static_cast<u32>(v.small[at]);
    }
    return x;
}
__attribute__((noinline)) u32 k_big(Voice& v, u32 x) {
    u32 at = x & 16383;
    for (u32 n = 0; n < kMany; ++n) {
        at = (at + 4093) & 16383;
        x += static_cast<u32>(v.big[at]);
    }
    return x;
}
__attribute__((noinline)) u32 k_write(Voice& v, u32 x) {
    u32 at = x & 255;
    for (u32 n = 0; n < kMany; ++n) {
        at = (at + 37) & 255;
        v.small[at] = static_cast<i32>(x);
        x += at;
    }
    return x;
}
// A member the loop must read and write each time, since sink may alias it,
// as an engine's phase beside its output.
__attribute__((noinline)) u32 k_member(Voice& v, u32* sink, u32 increment) {
    for (u32 n = 0; n < kMany; ++n) {
        v.member += increment;
        sink[n & 15] = v.member;
    }
    return v.member;
}
// The same with the member in a local for the loop.
__attribute__((noinline)) u32 k_local(Voice& v, u32* sink, u32 increment) {
    u32 member = v.member;
    for (u32 n = 0; n < kMany; ++n) {
        member += increment;
        sink[n & 15] = member;
    }
    v.member = member;
    return member;
}
__attribute__((noinline)) u32 k_sine(u32 x) {
    for (u32 n = 0; n < kSome; ++n) x += static_cast<u32>(sine(x * 5u + n)) + 2654435769u;
    return x;
}
__attribute__((noinline)) u32 k_poly(u32 x) {
    for (u32 n = 0; n < kSome; ++n) x += static_cast<u32>(poly(x * 5u + n)) + 2654435769u;
    return x;
}
__attribute__((noinline)) u32 callee(u32 x, u32 n) { return (x ^ n) + 2654435769u; }
__attribute__((noinline)) u32 k_call(u32 x) {
    for (u32 n = 0; n < kSome; ++n) x = callee(x, n);
    return x;
}
__attribute__((noinline)) u32 k_divide(u32 x) {
    for (u32 n = 0; n < kFew; ++n) x += 0xffffffffu / ((x >> 8) | 1u);
    return x;
}
__attribute__((noinline)) u32 k_wide(u32 x) {
    for (u32 n = 0; n < kSome; ++n) x += static_cast<u32>(wide(static_cast<i32>(x | 1u), kFactor) >> 31) + n;
    return x;
}
__attribute__((noinline)) u32 k_sum_voice(Voice& v, u32 x) {
    for (u32 n = 0; n < 64; ++n) {
        x += 86016u;
        x += static_cast<u32>(partial_sum(v.level, static_cast<i32>(x)));
    }
    return x;
}
__attribute__((noinline)) u32 k_sum_stack(Voice& v, u32 x) {
    i32 level[24];
    for (u32 k = 0; k < 24; ++k) level[k] = v.level[k];
    for (u32 n = 0; n < 64; ++n) {
        x += 86016u;
        x += static_cast<u32>(partial_sum(level, static_cast<i32>(x)));
    }
    return x;
}
// One multiply and one constant a step: in a loop, or as straight code whose
// every step differs, once small enough for the code cache and once not.
__attribute__((noinline)) u32 k_loop(u32 x) {
    u32 constant = 131;
    for (u32 n = 0; n < kMany; ++n) {
        x = static_cast<u32>(mul(static_cast<i32>(x), kFactor)) + constant;
        constant += 131;
    }
    return x;
}
#define CYCLES_STEP x = static_cast<u32>(mul(static_cast<i32>(x), kFactor)) + 131u * __COUNTER__;
#define CYCLES_4 CYCLES_STEP CYCLES_STEP CYCLES_STEP CYCLES_STEP
#define CYCLES_16 CYCLES_4 CYCLES_4 CYCLES_4 CYCLES_4
#define CYCLES_64 CYCLES_16 CYCLES_16 CYCLES_16 CYCLES_16
#define CYCLES_256 CYCLES_64 CYCLES_64 CYCLES_64 CYCLES_64
__attribute__((noinline)) u32 k_code_256(u32 x) {
    for (u32 n = 0; n < 8; ++n) {
        CYCLES_256
    }
    return x;
}
__attribute__((noinline)) u32 k_code_2048(u32 x) {
    CYCLES_256 CYCLES_256 CYCLES_256 CYCLES_256 CYCLES_256 CYCLES_256 CYCLES_256 CYCLES_256
    return x;
}
inline u32 lfsr(u32 r) { return (r >> 1) ^ ((0u - (r & 1u)) & 0xb4bcd35cu); }
__attribute__((noinline)) u32 k_lfsr(u32 x) {
    u32 r = x | 1u;
    for (u32 n = 0; n < kMany; ++n) {
        r = lfsr(r);
        x += r;
    }
    return x;
}
// A branch taken half the time at random: the predictor can't help.
__attribute__((noinline)) u32 k_even(u32 x) {
    u32 r = x | 1u;
    for (u32 n = 0; n < kMany; ++n) {
        r = lfsr(r);
        if (r & 2u) x = static_cast<u32>(mul(static_cast<i32>(x), kFactor)) + n;
        else x += r;
    }
    return x;
}
// The same branch taken once in 256: it can.
__attribute__((noinline)) u32 k_rare(u32 x) {
    u32 r = x | 1u;
    for (u32 n = 0; n < kMany; ++n) {
        r = lfsr(r);
        if ((r & 255u) == 0) x = static_cast<u32>(mul(static_cast<i32>(x), kFactor)) + n;
        else x += r;
    }
    return x;
}

inline void initialize(Voice& voice, Shared&, u32) {
    voice.phase = voice.member = 0;
    for (u32 n = 0; n < 256; ++n) voice.small[n] = kTable[n];
    for (u32 n = 0; n < 16384; ++n) voice.big[n] = kTable[n & 511];
    for (u32 n = 0; n < 24; ++n) voice.level[n] = (24 - static_cast<i32>(n)) << 16;
}
inline void start(Voice& voice, Shared&, u32) { voice.phase = 0; }
inline void destroy(Voice&, Shared&, u32) {}

inline void render(Voice& voice, Shared&, u32, opxy::Output output, opxy::Parameters parameters, opxy::Pitch pitch) {
    const i32 q31 = parameters[0] < 0 ? 0 : parameters[0];
    u32 kernel = (static_cast<u32>(q31) >> 16) * 24u >> 15;
    if (kernel > 23u) kernel = 23u;
    u32 x = voice.phase, sink[16];
    switch (kernel) {
        case 1: x = k_add(x); break;
        case 2: x = k_mul(x); break;
        case 3: x = k_index(x); break;
        case 4: x = k_table(x); break;
        case 5: x = k_stack(x); break;
        case 6: x = k_voice(voice, x); break;
        case 7: x = k_big(voice, x); break;
        case 8: x = k_write(voice, x); break;
        case 9: x = k_member(voice, sink, pitch[0]); break;
        case 10: x = k_local(voice, sink, pitch[0]); break;
        case 11: x = k_sine(x); break;
        case 12: x = k_poly(x); break;
        case 13: x = k_call(x); break;
        case 14: x = k_divide(x); break;
        case 15: x = k_wide(x); break;
        case 16: x = k_sum_voice(voice, x); break;
        case 17: x = k_sum_stack(voice, x); break;
        case 18: x = k_loop(x); break;
        case 19: x = k_code_256(x); break;
        case 20: x = k_code_2048(x); break;
        case 21: x = k_lfsr(x); break;
        case 22: x = k_even(x); break;
        case 23: x = k_rare(x); break;
        default: break;
    }
    // Every kernel's result reaches the output, beside a quiet saw: never silent.
    for (unsigned i = 0; i < opxy::block_frames; ++i) {
        output[i] = static_cast<i32>(voice.phase >> 4) - 134217728 + static_cast<i32>(x & 255u);
        voice.phase += pitch[i];
    }
}
}
