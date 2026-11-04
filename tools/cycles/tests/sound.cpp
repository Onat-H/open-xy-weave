// Every kernel renders, within the declared peak and not silent.
#include "../engine.cpp"
#include <cstdio>

int main() {
    static cycles::Voice voice;
    static cycles::Shared shared;
    opxy::u32 pitch[opxy::block_frames];
    for (unsigned i = 0; i < opxy::block_frames; ++i) pitch[i] = 42852281u;  // 440 Hz at 44.1 kHz
    opxy::i32 output[opxy::block_frames];
    cycles::initialize(voice, shared, 1);
    bool good = true;
    for (unsigned kernel = 0; kernel < 24; ++kernel) {
        const opxy::i32 parameters[8] = {static_cast<opxy::i32>((kernel * 2u + 1u) * (0x80000000u / 48u)), 0, 0, 0};
        cycles::start(voice, shared, 1);
        for (unsigned block = 0; block < 4; ++block) {
            cycles::render(voice, shared, 1, output, parameters, pitch);
            bool sounding = false;
            for (unsigned i = 0; i < opxy::block_frames; ++i) {
                sounding = sounding || output[i] != 0;
                good = good && output[i] >= -1073741824 && output[i] <= 1073741824;
            }
            good = good && sounding;
        }
    }
    if (!good) std::puts("FAIL silent or above the declared peak");
    return good ? 0 : 1;
}
