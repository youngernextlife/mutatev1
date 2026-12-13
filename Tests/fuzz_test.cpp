#include "../Source/Core.h"
#include <cstdio>
using namespace mutate;
static std::vector<float> make (int kind, double sr)
{
    const int n = (int) (0.8 * sr); std::vector<float> x ((size_t) n, 0.f); Rng r (5 + kind);
    for (int i = 0; i < n; ++i)
    {
        const double t = i / sr; double v = 0;
        switch (kind)
        {
            case 0: v = std::sin (2 * kPi * 55 * t * (1 + 4 * std::exp (-40 * t))) * std::exp (-5 * t); break;                 // kick
            case 1: v = (r.next() - 0.5) * 2 * std::exp (-25 * t); break;                                                      // hat/noise
            case 2: v = std::sin (2 * kPi * 440 * t) * std::exp (-3 * t); break;                                               // sine
            case 3: for (int k = 1; k < 20; ++k) v += std::sin (2 * kPi * 98 * k * t) / k; v *= std::exp (-2 * t); break;       // saw bass
            case 4: v = (i < 40 ? 1.0 : 0.0) * (r.next() - 0.5); break;                                                        // click
            case 5: v = 3.0 * std::sin (2 * kPi * 200 * t) * std::exp (-1 * t); v = std::max (-1.0, std::min (1.0, v)); break;  // clipped
            default: v = std::sin (2 * kPi * 220 * t) * std::sin (2 * kPi * 7 * t) + 0.3 * (r.next() - 0.5); break;            // vocal-ish
        }
        x[(size_t) i] = (float) (v * 0.8);
    }
    for (int i = 0; i < 200; ++i) x.insert (x.begin(), 0.f);
    return x;
}
int main()
{
    int bad = 0;
    for (int kind = 0; kind < 7; ++kind)
    {
        auto raw = make (kind, 44100);
        auto c = conformToC (raw.data(), (int) raw.size(), 44100);
        auto an = analyzeHarmonics (c.data, c.period, c.pitched);
        auto dna = std::make_shared<DNA> (extractDNA (c.data, an, c.rootMidi));
        auto src = std::make_shared<Audio>(); src->l = c.data;
        auto dirs = geneDirs (7, 8);
        for (int b = -1; b < 8; ++b)
        {
            Genes g {}; if (b >= 0) g = offsetsFor (dirs[(size_t) b], 1.0, 0.3);
            auto spec = makeSpec (g, dna, an, src); Safety s; auto bake = bakeHybrid (spec, 1.0, kSR, &s, c.data);
            for (double hostSR : { 44100.0, 48000.0, 96000.0 })
                for (int note : { 36, 60, 84 })
                {
                    HybridVoice v; v.start (spec, std::pow (2.0, (note - 60) / 12.0), hostSR, true, 3, true, s);
                    int n = (int) (1.0 * hostSR); std::vector<float> l ((size_t) n, 0.f), r ((size_t) n, 0.f);
                    for (int p = 0; p < n; p += 64) if (! v.render (l.data() + p, r.data() + p, std::min (64, n - p))) break;
                    double pk = 0, e = 0; bool nan = false;
                    for (int i = 0; i < n; ++i) { if (! std::isfinite (l[(size_t) i]) || ! std::isfinite (r[(size_t) i])) nan = true; pk = std::max ({ pk, (double) std::fabs (l[(size_t) i]), (double) std::fabs (r[(size_t) i]) }); e += l[(size_t) i] * l[(size_t) i]; }
                    // high-frequency (aliasing/hiss) share: energy of first difference vs signal
                    double d = 0; for (int i = 1; i < n; ++i) { const double q = l[(size_t) i] - l[(size_t) i - 1]; d += q * q; }
                    const double hf = e > 0 ? d / e : 0;
                    if (nan || pk > 0.95 || (e > 0 && hf > 3.5)) { ++bad; std::printf ("BAD kind %d branch %d sr %.0f note %d: nan=%d peak=%.3f hf=%.2f\n", kind, b, hostSR, note, nan, pk, hf); }
                }
        }
    }
    std::printf ("%d problem renders\n", bad);
    return bad != 0;
}
