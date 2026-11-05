#pragma once
// Plaits' ParticleEngine (plaits/dsp/engine/particle_engine.cc) with its
// Particle (plaits/dsp/noise/particle.h) and Diffuser
// (plaits/dsp/fx/diffuser.h), in fixed point.
#include "engines.h"
#include "noise_diffuser.h"
#include "noise_filter.h"

namespace weave {
namespace noise {
// A particle's band-pass over a chunk, beside the others'.
struct BandLane {
    i32 g, G, K, k;      // its coefficients and G pre_gain (Q27)
    i32 s1, s2;          // Q22
    unsigned at;         // the sample of the chunk's first impulse, or kChunk
    i32 ng, nG, nK, nk;  // the tuning that impulse brings
    const i32* s;        // the chunk's impulses, Q31
};

// The particle engine's controls for a block.
struct ParticleControls {
    u32 density;     // Q32, floor(density 2^32): the threshold Plaits' u <= density meets
    Float exact;     // density itself, for u / density
    Reciprocal over_density;
    u32 r;           // 1 / q, Q25
    Float spread_q;  // 0.5 / sqrt(q sqrt(density)), the pre-gain without its 1 / sqrt(f)
    i32 spread;      // 48 harmonics^2 semitones, as Q24 octaves
};

// Plaits' Particle: random impulses at a density, each render's first one
// retuning a band-pass a random interval from the note. A band-pass that
// has rung down below 2^-16 of full scale rests until its next impulse.
class Particle {
 public:
    void init() {
        filter_.init();
        k_ = 0;
        resting_ = true;
    }

    // The chunk's impulses s (Q31), added to aux (Q28), and its band-pass in
    // the lane; whether the band-pass runs this chunk.
    bool impulses(bool sync, const ParticleControls& c, u32 f0, Random& random, i32* s, i32* aux, bool want_out,
                  BandLane& l) const {
        u32 u = next(random, c.density);
        if (sync) u = c.density;
        l.at = kChunk;
        for (unsigned i = 0; i < kChunk; ++i) {
            s[i] = 0;
            if (u <= c.density) {
                // s = u / density: u brought to the density's scale, below its mantissa.
                const i32 t = over(u << (-32 - c.exact.e), c.over_density);
                s[i] = t >= kOne30 ? kOne31 : t * 2;
                aux[i] += s[i] >> 3;
                if (l.at == kChunk) {  // can_randomize_frequency
                    const i32 v = static_cast<i32>(float_word(random.word()) - 0x80000000u);  // 2 u - 1, Q31
                    if (want_out) {
                        const u32 f = transpose(f0, mul(v, c.spread), kMaxFrequency);  // min(f0 2^(spread v / 12), 0.25)
                        const SvfCoefficients n = svf_coefficients(tan_dirty(f), c.r);
                        l.ng = n.g;
                        l.nG = n.G;
                        l.nK = n.K;
                        // pre_gain = 0.5 / sqrt(q f sqrt(density)); the filter's input
                        // pre_gain s enters as G pre_gain s, Q27.
                        l.nk = signed_of(times(times(make(static_cast<u32>(n.G), -31), c.spread_q), rsqrt(make(f, -32))), 27);
                    }
                    l.at = i;
                }
            }
            u = next(random, c.density);
        }
        if (!want_out || (l.at == kChunk && resting_)) return false;
        l.g = filter_.g;
        l.G = filter_.G;
        l.K = filter_.K;
        l.k = k_;
        l.s1 = filter_.s1;
        l.s2 = filter_.s2;
        l.s = s;
        return true;
    }

    // Svf::process over the chunk, its band-pass added to sum, the input
    // pre_gain s entering as G pre_gain s; below f = 0.25, g stays below 1.
    // Q22. A chunk without impulses only rings.
    static void run(BandLane& l, i32* sum) {
        i32 g = l.g, G = l.G, K = l.K, s1 = l.s1, s2 = l.s2;
        const i32 limit = Svf::kLimit;
        if (l.at == kChunk) {
            for (unsigned i = 0; i < kChunk; ++i) {
                const i32 v1 = -mul(G, s2) - mul(K, s1);
                const i32 bp = v1 + s1;
                s1 = clamp(bp + v1, -limit, limit);
                const i32 v2 = mul(g, bp);
                const i32 lp = v2 + s2;
                s2 = clamp(lp + v2, -limit, limit);
                sum[i] += clamp(bp, -limit, limit);
            }
        } else {
            i32 k = l.k;
            const i32* const s = l.s;
            for (unsigned i = 0; i < kChunk; ++i) {
                if (i == l.at) {
                    g = l.ng;
                    G = l.nG;
                    K = l.nK;
                    k = l.nk;
                }
                const i32 v1 = (mul(k, s[i]) >> 5) - mul(G, s2) - mul(K, s1);
                const i32 bp = v1 + s1;
                s1 = clamp(bp + v1, -limit, limit);
                const i32 v2 = mul(g, bp);
                const i32 lp = v2 + s2;
                s2 = clamp(lp + v2, -limit, limit);
                sum[i] += clamp(bp, -limit, limit);
            }
            l.k = k;
        }
        l.g = g;
        l.G = G;
        l.K = K;
        l.s1 = s1;
        l.s2 = s2;
    }

    void end(const BandLane& l) {
        filter_.g = l.g;
        filter_.G = l.G;
        filter_.K = l.K;
        k_ = l.k;
        filter_.s1 = l.s1;
        filter_.s2 = l.s2;
        resting_ = absolute(l.s1) <= 64 && absolute(l.s2) <= 64;  // 2^-16, Q22
        if (resting_) filter_.reset();
    }

 private:
    // GetFloat(): the word as Plaits rounds it, where that decides u <= density.
    static u32 next(Random& random, u32 density) {
        const u32 w = random.word();
        return w > density + 8 ? w : float_word(w);  // rounding moves a word below 2^27 by at most 4
    }

    Svf filter_;
    i32 k_;  // G pre_gain, Q27, below 16
    bool resting_;
};
}  // namespace noise

// Plaits' ParticleEngine, "particle noise": six streams of random impulses
// at a density TIMBRE sets, each through a band-pass at a random interval
// from the note, up to four octaves either way as HARMONICS rises, then a
// low-pass at the note. MORPH below the middle diffuses them through a
// granular reverb, above it raises the band-passes' resonance. AUX: the raw
// impulses. A note starts with all six at once: AUX's 6 and OUT's ring (up
// to 20 at high notes) are held at Q29's ±4 for that moment only; the
// filters and the diffuser keep their own range (Q22).
class ParticleEngine {
 public:
    static const bool kPorted = true;

    void init() {
        random_.init();
        for (unsigned i = 0; i < kParticles; ++i) particle_[i].init();
        diffuser_.init();
        post_filter_.init();
        post_f_ = 0;
        held_.init();
    }

    void prepare(const Controls& c, u32) {
        using noise::Float;
        sync_ = (c.trigger & kTriggerRisingEdge) != 0;
        if (held_.same(c, 0)) return;
        // density = NoteToFrequency(60 + 72 timbre^2)^2 / 6.
        const i32 t2 = mul(c.timbre, c.timbre);
        const Float density_sqrt = noise::times(noise::make(kA4, -32), noise::exp2(mul(t2, 6 << 24) - 12582912));  // 2^(6 t^2 - 0.75) A4
        const Float density = noise::times(noise::times(density_sqrt, density_sqrt), noise::make(715827883, -32));  // / 6
        controls_.exact = density;
        controls_.density = noise::fixed_of(density, 32);
        controls_.over_density = noise::inverse(density.m);
        // q = 0.5 + 2^(20 (morph - 0.5)) above the middle, 1.5 below; Q21.
        const i32 above = c.morph > kOne30 ? mul(c.morph - kOne30, 20 << 24) : 0;
        const u32 q21 = noise::fixed_of(noise::exp2(above), 21) + (1u << 20);
        const Reciprocal rq = noise::inverse(q21);
        controls_.r = static_cast<u32>(rq.scale) >> (16 - rq.shift);  // 2^46 / q21
        const Float sqrt_density = noise::times(density_sqrt, noise::make(1753413056, -32));  // / sqrt(6)
        controls_.spread_q = noise::times(noise::rsqrt(noise::times(noise::make(q21, -21), sqrt_density)), noise::make(1, -1));
        controls_.spread = mul(mul(c.harmonics, c.harmonics), 4 << 24);  // 4 h^2 octaves
        // Diffusion below the middle: (2 |morph - 0.5|)^2.
        i32 diffusion = 0;
        if (c.morph < kOne30) {
            const i32 raw = c.morph <= 0 ? kOne31 : (kOne30 - c.morph) * 2;
            diffusion = mul(raw, raw);
        }
        amount_ = mul(mul(diffusion, diffusion), 1717986918);  // 0.8 diffusion^2
        rt_ = (diffusion >> 1) + (1 << 29);                    // 0.5 diffusion + 0.25
    }

    void render(unsigned chunk, u32 f0, i32* out, i32* aux, bool want_out, bool want_aux) {
        f0 = noise::note_range(f0);
        const bool sync = sync_ && chunk == 0;
        i32 o[kChunk], a[kChunk];
        for (unsigned i = 0; i < kChunk; ++i) o[i] = a[i] = 0;
        // The impulses, particle by particle in Plaits' order of random words;
        // then the running band-passes, one after the other.
        i32 s[kParticles][kChunk];
        noise::BandLane lane[kParticles];
        unsigned index[kParticles], count = 0;
        for (unsigned p = 0; p < kParticles; ++p)
            if (particle_[p].impulses(sync, controls_, f0, random_, s[p], a, want_out, lane[count])) index[count++] = p;
        for (unsigned i = 0; i < kChunk; ++i) aux[i] = want_aux ? clamp(a[i], -(1 << 30), (1 << 30) - 1) * 2 : 0;  // Q28 to Q29
        if (!want_out) {
            for (unsigned i = 0; i < kChunk; ++i) out[i] = 0;
            return;
        }
        for (unsigned k = 0; k < count; ++k) {
            noise::Particle::run(lane[k], o);
            particle_[index[k]].end(lane[k]);
        }
        // The post filter: a low-pass at the note (below 0.49), q 0.5.
        const u32 post = f0 < 2104533975u ? f0 : 2104533975u;
        if (post != post_f_) {
            post_filter_.set(noise::tan_dirty(post), 1u << 26);
            post_f_ = post;
        }
        for (unsigned i = 0; i < kChunk; ++i) {
            i32 lp;
            post_filter_.process(clamp(o[i], -noise::Svf::kLimit, noise::Svf::kLimit), lp);
            o[i] = clamp(lp, -noise::Svf::kLimit, noise::Svf::kLimit);
        }
        // At a diffusion of 0 (MORPH from the middle up) Plaits' diffuser passes
        // its input unchanged; the port lets it rest, so its lines hold older
        // sound when MORPH comes back down, mixed in from an amount of 0.
        if (amount_) diffuser_.process(amount_, rt_, o);
        // Q22 to Q29, within its ±4; the codec clip after engine.cpp's limiter
        // is at 1.0. Only a note's first moment reaches it.
        for (unsigned i = 0; i < kChunk; ++i) out[i] = clamp(o[i], -((1 << 24) - 1), (1 << 24) - 1) * 128;
    }

 private:
    static const unsigned kParticles = 6;

    Random random_;
    noise::Particle particle_[kParticles];
    noise::Diffuser diffuser_;
    noise::Svf post_filter_;
    u32 post_f_;
    // Per block.
    noise::ParticleControls controls_;
    i32 amount_, rt_;
    bool sync_;
    HeldControls held_;
};
}  // namespace weave
