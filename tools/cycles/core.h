#pragma once
#include <opxy/audio.hpp>

namespace cycles {
struct Voice {
    opxy::u32 phase, member;
    opxy::i32 small[256];  // fits the data cache
    opxy::i32 big[16384];  // 64 KB: does not
    opxy::i32 level[24];
};
struct Shared {};
}
