// Host time of one voice block per model, through engine.cpp as the OP-XY
// calls it, at every control's default (0.5) and Aux at either end. The
// SDK's CPU estimate times the same way against its own reference loop; for
// scale, at defaults FM (model 2) is about 2.3 us here and 18,000 there.
// Host figures are not device cycles: the SDK's portable Q31 multiply costs
// several host instructions, one on the Blackfin. From the repository root:
//   c++ -std=c++11 -O2 -I../open-xy/sdk/include -Imachines/weave \
//       tools/reference/timing.cpp -o local/timing && local/timing [model...]
#include "engine.cpp"
#include "core.cpp"
#include "tables.cpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv) {
    static weave::Voice voice;
    static weave::Shared shared;
    opxy::u32 pitch[opxy::block_frames];
    opxy::i32 out[opxy::block_frames];
    for (unsigned i = 0; i < opxy::block_frames; ++i) pitch[i] = 26214059u;  // note 60 at 44.1 kHz
    for (int model = 0; model < weave::kModels; ++model) {
        bool listed = argc == 1;
        for (int a = 1; a < argc; ++a) listed = listed || std::atoi(argv[a]) == model;
        if (!listed || !weave::ported(static_cast<opxy::u32>(model))) continue;
        for (int aux = 0; aux < 2; ++aux) {
            const opxy::i32 p[8] = {static_cast<opxy::i32>((model + 0.5) / weave::kModels * 2147483647.0),
                                    1 << 30, 1 << 30, 1 << 30, aux ? 0x7fffffff : 0, 0, 0, 0};
            weave::initialize(voice, shared, 1);
            weave::start(voice, shared, 1);
            for (int b = 0; b < 200; ++b) weave::render(voice, shared, 1, out, p, pitch);
            long long sink = 0;
            const auto t0 = std::chrono::steady_clock::now();
            for (int b = 0; b < 20000; ++b) {
                weave::render(voice, shared, 1, out, p, pitch);
                sink += out[3];
            }
            const auto t1 = std::chrono::steady_clock::now();
            std::printf("model %2d, Aux %d: %.2f us a block%s\n", model, aux,
                        std::chrono::duration<double, std::micro>(t1 - t0).count() / 20000, sink == 1 ? " " : "");
        }
    }
    return 0;
}
