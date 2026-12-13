#include "../Source/Core.h"
#include <cstdio>
using namespace mutate;
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { ++fails; std::printf("FAIL: "); std::printf(__VA_ARGS__); std::printf("\n"); } else { std::printf("ok:   "); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static std::vector<float> synth (double f, double sr, double sec, double lead)
{
    std::vector<float> x ((size_t) ((sec + lead) * sr), 0.f);
    Rng r (3);
    for (size_t i = (size_t) (lead * sr); i < x.size(); ++i)
    {
        const double t = (i - lead * sr) / sr; double v = 0;
        for (int k = 1; k <= 8; ++k) v += std::sin (2 * kPi * f * k * t + k) / k;
        x[i] = (float) (v * std::exp (-6 * t) + 0.05 * (r.next() - 0.5) * std::exp (-30 * t));
    }
    return x;
}
static double pitchOf (const std::vector<float>& v, double sr)
{
    float c; const double P = estimatePeriod (v.data(), (int) v.size(), sr, c);
    return P > 0 ? sr / P : 0;
}
int main()
{
    const double srIn = 48000;
    auto raw = synth (155.0, srIn, 1.0, 0.123);          // roughly D#3 with 123 ms of silence
    auto c = conformToC (raw.data(), (int) raw.size(), srIn);
    const double f = pitchOf (c.data, kSR);
    CHECK (std::fabs (f - 130.81) < 1.0, "pitch locked to C3: %.2f Hz", f);
    CHECK (leadSilenceEnd (c.data.data(), (int) c.data.size(), kSR) < 0.003 * kSR, "leading silence trimmed (%d samples)", leadSilenceEnd (c.data.data(), (int) c.data.size(), kSR));
    auto an = analyzeHarmonics (c.data, c.period, c.pitched);
    auto dna = std::make_shared<DNA> (extractDNA (c.data, an, c.rootMidi));
    auto src = std::make_shared<Audio>(); src->l = c.data;
    CHECK (an.pitched && an.N > 8, "harmonics tracked: N=%d, noise %.2f", an.N, an.noise);
    auto dirs = geneDirs (1234, 8);
    int n = 0; double worst = 0;
    for (size_t b = 0; b < 8; ++b)
        for (double t : { 0.0, 0.4, 0.9, 1.25 })
        {
            auto spec = makeSpec (offsetsFor (dirs[b], t, 0.3), dna, an, src);
            Safety s; auto a = bakeHybrid (spec, 1.0, kSR, &s, c.data);
            float pk = 0; for (float v : a.l) pk = std::max (pk, std::fabs (v)); for (float v : a.r) pk = std::max (pk, std::fabs (v));
            worst = std::max (worst, (double) pk);
            const double fp = pitchOf (a.l, kSR);
            if (t < 0.5) { CHECK (std::fabs (fp - 130.8) < 3.0 || fp == 0, "branch %zu t=%.2f pitch %.1f peak %.3f gain %.2f", b, t, fp, pk, s.gain); }
            ++n;
        }
    CHECK (worst <= 0.8901, "%d variations, worst peak %.4f <= 0.89", n, worst);
    // live voice == baked
    {
        auto spec = makeSpec (offsetsFor (dirs[0], 0.6, 0.3), dna, an, src);
        Safety s; auto a = bakeHybrid (spec, 1.0, kSR, &s, c.data);
        HybridVoice v; v.start (spec, 1.0, kSR, true, 1u, true, s);
        std::vector<float> l (a.l.size(), 0.f), r (a.l.size(), 0.f);
        v.render (l.data(), r.data(), (int) l.size());
        double sab = 0, saa = 0, sbb = 0; for (size_t i = 0; i < l.size(); ++i) { sab += l[i] * a.l[i]; saa += l[i] * l[i]; sbb += a.l[i] * a.l[i]; }
        CHECK (sab / std::sqrt (saa * sbb + 1e-12) > 0.97, "live voice vs baked correlation %.4f", sab / std::sqrt (saa * sbb + 1e-12));
        // transposed playback: key up an octave
        HybridVoice v2; v2.start (spec, 2.0, 44100.0, true, 2u, true, s);
        std::vector<float> l2 (22050, 0.f), r2 (22050, 0.f); v2.render (l2.data(), r2.data(), 22050);
        CHECK (std::fabs (pitchOf (l2, kSR) - 261.6) < 6.0, "octave-up key pitch %.1f", pitchOf (l2, kSR));
        // release gates within 10 ms
        HybridVoice v3; v3.start (spec, 1.0, 48000.0, true, 3u, true, s);
        std::vector<float> l3 (4800, 0.f), r3 (4800, 0.f); v3.render (l3.data(), r3.data(), 480); v3.release();
        int total = 0; bool alive = true; while (alive && total < 4000) { alive = v3.render (l3.data() + total, r3.data() + total, 16); total += 16; }
        CHECK (! alive && total <= 560, "release ended after %d samples at 48k (<=10ms=480 +block)", total);
    }
    // Mode 2
    {
        std::vector<PoolItem> pool;
        for (int i = 0; i < 4; ++i)
        {
            auto raw2 = synth (100.0 + i * 37.0, srIn, 0.6, 0.05 * i);
            auto c2 = conformToC (raw2.data(), (int) raw2.size(), srIn);
            PoolItem p; p.name = i == 0 ? "kick_01" : i == 1 ? "snare_x" : i == 2 ? "pad_c" : "hat"; p.cat = categorize (p.name); p.id = p.name + ".wav";
            p.audio = std::make_shared<Audio>(); const_cast<Audio&> (*p.audio).l = c2.data; p.pitched = true; pool.push_back (p);
        }
        auto layers = composeLayers (3, 0.7f, pool, 99, { "kick_01.wav" }, false, {});
        MixInfo mi; auto mix = bakeLayers (layers, pool, nullptr, true, &mi);
        float pk = 0; for (float v : mix.l) pk = std::max (pk, std::fabs (v));
        CHECK (layers.size() >= 2 && layers[0].primary && layers[0].pan == 0, "mode 2: %zu layers, root pan 0", layers.size());
        bool pans = true; for (size_t i = 1; i < layers.size(); ++i) pans &= std::fabs (layers[i].pan) >= 0.149f && std::fabs (layers[i].pan) <= 0.351f;
        CHECK (pans, "secondary pans within 0.15-0.35");
        CHECK (pk <= 0.8901f && pk > 0.1f, "mode 2 mix peak %.3f (flip %d nudge %d dup %d, suppress %.1f dB, comp %.1f dB)", pk, mi.flipped, mi.nudged, mi.dup, mi.suppressDb, mi.compDb);
    }
    std::printf (fails ? "\n%d FAILED\n" : "\nALL PASSED\n", fails);
    return fails ? 1 : 0;
}
