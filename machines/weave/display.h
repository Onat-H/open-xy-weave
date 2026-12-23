#pragma once
#include <opxy/ui/PageHeader.hpp>

namespace weave {
// Matches resources.display in definition.json: paths, points, nodes, texts, palette.
using Frame = opxy::draw::Frame<2, 64, 44, 17, 12>;
// Samples of the wave the screen shows: two cycles, 32 each.
const opxy::u32 kWaveSamples = 64;

struct DisplayState {
    opxy::draw::PageHeader header;
    opxy::draw::NoteTracker notes;
    opxy::u32 initialized, track, note_serial;
    opxy::i32 key[5];     // model, harmonics, timbre, morph and aux the controls last showed
    opxy::u32 version;    // changes whenever the wave does
    opxy::u32 live;       // the screen's engine runs on from its last window
    opxy::i32 level;      // how loud the sound is, as the screen follows it, Q20
    opxy::i32 hit;        // a note's accent, easing out over 0.15 s, Q10
    opxy::i32 hit_time;   // Q10 seconds since the note
    opxy::i32 since;      // Q10 seconds since the last window
    opxy::i32 peak;       // the wave's recent peak, Q13
    opxy::u32 beat;       // the voices' block count at the last frame
    opxy::u32 metered;    // the count has moved: the voices' level reaches the screen
    opxy::i32 loud;       // the level the voices play at, Q20
    opxy::i16 wave[kWaveSamples];  // what Aux lets you hear, Q13
};
}
