#pragma once
#include <opxy/page_header.hpp>

namespace weave {
// Matches resources.display in definition.json: paths, points, nodes, texts, palette.
using Frame = opxy::draw::Frame<2, 64, 130, 16, 4>;
// Samples of each wave the loom shows: two cycles, 32 each.
const opxy::u32 kWaveSamples = 64;

struct DisplayState {
    opxy::draw::PageHeader header;
    opxy::u32 initialized, track, note_serial;
    opxy::i32 flight, flight_time;  // the shuttle's remaining distance (Q10 of the run) and time (Q10 s)
    opxy::u32 fabric, version;      // the newest fabric row; changes whenever the waves do
    opxy::i32 key[4];               // model, harmonics, timbre and morph the waves were drawn for
    opxy::i16 out[kWaveSamples], aux[kWaveSamples];  // Q13
};
}
