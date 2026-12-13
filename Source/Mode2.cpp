#include "Core.h"
#include <map>

namespace mutate
{
static std::string lower (std::string s) { for (auto& c : s) c = (char) std::tolower ((unsigned char) c); return s; }
static bool has (const std::string& s, std::initializer_list<const char*> keys) { for (auto k : keys) if (s.find (k) != std::string::npos) return true; return false; }

std::string categorize (const std::string& nameIn)
{
    const auto n = lower (nameIn);
    if (has (n, { "kick", "bd_", "bassdrum" })) return "kick";
    if (has (n, { "snare", "rim", "sd_" })) return "snare";
    if (has (n, { "clap" })) return "clap";
    if (has (n, { "hat", "hh", "cymbal", "ride", "crash" })) return "hat";
    if (has (n, { "808", "sub", "bass" })) return "bass";
    if (has (n, { "vox", "vocal", "voice", "chant", "choir" })) return "vocal";
    if (has (n, { "pad", "string", "keys", "piano", "pluck", "lead", "synth", "bell" })) return "tonal";
    if (has (n, { "fx", "riser", "noise", "sweep", "impact", "foley" })) return "fx";
    if (has (n, { "perc", "tom", "shaker", "conga", "tamb" })) return "perc";
    return "other";
}
int categoryHue (const std::string& c)
{
    static const std::map<std::string, int> h { { "kick", 8 }, { "snare", 30 }, { "clap", 48 }, { "hat", 62 }, { "bass", 200 }, { "vocal", 300 }, { "tonal", 260 }, { "fx", 150 }, { "perc", 20 } };
    auto it = h.find (c); return it == h.end() ? 220 : it->second;
}
float defaultGain (const Layer& l)
{
    if (l.primary) return 1.0f;
    float g = l.cat == "hat" || l.cat == "fx" ? 0.45f : l.cat == "bass" ? 0.7f : 0.6f;
    return g;
}

std::vector<Layer> composeLayers (int node, float intensity, const std::vector<PoolItem>& pool, uint32_t seed, const std::vector<std::string>& featured, bool hasBase, const std::vector<Layer>& prev)
{
    Rng rng (seed * 7919u + (uint32_t) node * 104729u + 5u);
    std::vector<Layer> out;
    auto mk = [&] (const PoolItem& p, bool primary)
    {
        Layer l; l.id = p.id; l.name = p.name; l.cat = p.cat.empty() ? categorize (p.name) : p.cat; l.primary = primary; l.gain = 1; l.stretch = 1; l.octave = 0;
        return l;
    };
    auto find = [&] (const std::string& id) -> const PoolItem* { for (auto& p : pool) if (p.id == id) return &p; return nullptr; };
    // keep locked layers from the previous bake
    for (auto& l : prev) if (l.locked && (l.id == "base" || find (l.id))) out.push_back (l);
    if (out.empty() || ! std::any_of (out.begin(), out.end(), [] (const Layer& l) { return l.primary; }))
    {
        if (hasBase && std::none_of (out.begin(), out.end(), [] (const Layer& l) { return l.id == "base"; }))
        { Layer b; b.id = "base"; b.name = "current sound"; b.cat = "other"; b.primary = true; b.gain = 1; out.insert (out.begin(), b); }
        else if (! pool.empty())
        {
            const PoolItem* p = nullptr;
            for (auto& f : featured) if ((p = find (f))) break;
            if (! p) p = &pool[(size_t) (rng.next() * pool.size()) % pool.size()];
            if (std::none_of (out.begin(), out.end(), [&] (const Layer& l) { return l.id == p->id; })) out.insert (out.begin(), mk (*p, true));
        }
        if (! out.empty()) out.front().primary = true;
    }
    const int target = 2 + (int) std::floor (clampT (intensity, 0.f, 1.f) * 2.0f + rng.next() * 1.4f);
    int guard = 0;
    while ((int) out.size() < std::min (target, (int) pool.size() + (hasBase ? 1 : 0)) && guard++ < 200 && ! pool.empty())
    {
        const PoolItem& p = pool[(size_t) (rng.next() * pool.size()) % pool.size()];
        if (std::any_of (out.begin(), out.end(), [&] (const Layer& l) { return l.id == p.id; })) continue;
        const auto cat = p.cat.empty() ? categorize (p.name) : p.cat;
        int same = 0; for (auto& l : out) same += l.cat == cat;
        if (same >= 1 && rng.next() < 0.7f) continue;
        out.push_back (mk (p, false));
    }
    int side = (node & 1) ? 1 : -1;
    for (auto& l : out)
    {
        if (l.locked) continue;
        if (! l.manualGain) l.gain = defaultGain (l);
        if (l.primary) { l.pan = 0; continue; }
        const float r = rng.next();
        if (! l.locked && intensity > 0.2f)
        {
            if (r < 0.25f * intensity) l.octave = -12; else if (r < 0.5f * intensity) l.octave = 12; else l.octave = 0;
            const float q = rng.next();
            l.stretch = q < 0.2f * intensity ? 2.0 : q < 0.4f * intensity ? 0.5 : 1.0;
            l.reverse = rng.next() < 0.12f * intensity;
        }
        l.pan = side * (0.15f + 0.2f * rng.next()); side = -side;
    }
    return out;
}

static std::vector<float> lowBand (const std::vector<float>& x, double sr, int n)
{
    std::vector<float> y ((size_t) n, 0.f);
    const float c = (float) std::exp (-2 * kPi * 200.0 / sr);
    float z1 = 0, z2 = 0;
    for (int i = 0; i < n; ++i) { const float v = i < (int) x.size() ? x[(size_t) i] : 0.f; z1 = (1 - c) * v + c * z1; z2 = (1 - c) * z1 + c * z2; y[(size_t) i] = z2; }
    return y;
}
static double corrAt (const std::vector<float>& a, const std::vector<float>& b, int lag)
{
    double s = 0, ea = 1e-12, eb = 1e-12;
    const int n = (int) std::min (a.size(), b.size());
    for (int i = std::max (0, -lag); i < n && i + lag < n; ++i) { const double x = a[(size_t) i + 0], y = b[(size_t) (i + lag)]; s += x * y; ea += x * x; eb += y * y; }
    return s / std::sqrt (ea * eb);
}

static void resonanceSuppress (Audio& a, MixInfo* info)
{
    const int W = 2048, H = 512;
    const int n = a.size();
    std::vector<double> win ((size_t) W);
    for (int i = 0; i < W; ++i) win[(size_t) i] = 0.5 - 0.5 * std::cos (2 * kPi * i / W);
    const double binHz = a.sr / W, thr = std::pow (10.0, 5.5 / 20), maxCut = 4.5, depth = 0.4;
    float maxRed = 0;
    for (auto* ch : { &a.l, &a.r })
    {
        std::vector<double> out ((size_t) n + W, 0.0), norm ((size_t) n + W, 0.0), re ((size_t) W), im ((size_t) W), mag ((size_t) W / 2), sm ((size_t) W / 2);
        for (int p = -W + H; p < n; p += H)
        {
            for (int i = 0; i < W; ++i) { const int j = p + i; re[(size_t) i] = (j >= 0 && j < n ? (*ch)[(size_t) j] : 0.f) * win[(size_t) i]; im[(size_t) i] = 0; }
            fft (re.data(), im.data(), W);
            for (int b = 0; b < W / 2; ++b) mag[(size_t) b] = std::hypot (re[(size_t) b], im[(size_t) b]) + 1e-9;
            for (int b = 0; b < W / 2; ++b)
            {
                const int w = std::max (2, b / 6); double s = 0; int c = 0;
                for (int k = std::max (0, b - w); k <= std::min (W / 2 - 1, b + w); ++k) { s += mag[(size_t) k]; ++c; }
                sm[(size_t) b] = s / c;
            }
            for (int b = 1; b < W / 2; ++b)
            {
                const double f = b * binHz; double g = 1;
                if (f >= 220 && f <= 12000)
                {
                    const double ratio = mag[(size_t) b] / sm[(size_t) b];
                    if (ratio > thr) { const double cutDb = std::min (maxCut, 20 * std::log10 (ratio / thr) * depth * 2); g = std::pow (10.0, -cutDb / 20); maxRed = std::max (maxRed, (float) cutDb); }
                }
                re[(size_t) b] *= g; im[(size_t) b] *= g; re[(size_t) (W - b)] *= g; im[(size_t) (W - b)] *= g;
            }
            for (auto& v : im) v = -v;
            fft (re.data(), im.data(), W);
            for (int i = 0; i < W; ++i) { const int j = p + i; if (j >= 0 && j < n) { out[(size_t) j] += re[(size_t) i] / W * win[(size_t) i]; norm[(size_t) j] += win[(size_t) i] * win[(size_t) i]; } }
        }
        for (int i = 0; i < n; ++i) (*ch)[(size_t) i] = (float) (norm[(size_t) i] > 1e-6 ? out[(size_t) i] / norm[(size_t) i] : 0.0);
    }
    if (info) info->suppressDb = maxRed;
}

static void busCompress (Audio& a, MixInfo* info)
{
    const double thr = std::pow (10.0, -16.0 / 20), atk = std::exp (-1.0 / (0.006 * a.sr)), rel = std::exp (-1.0 / (0.140 * a.sr));
    double env = 0, minG = 1;
    for (int i = 0; i < a.size(); ++i)
    {
        const double lvl = std::max (std::fabs (a.l[(size_t) i]), std::fabs (a.r[(size_t) i]));
        env = lvl > env ? atk * env + (1 - atk) * lvl : rel * env + (1 - rel) * lvl;
        double g = 1;
        if (env > thr) g = std::pow (env / thr, 1.0 / 2.0 - 1.0);
        minG = std::min (minG, g);
        a.l[(size_t) i] *= (float) g; a.r[(size_t) i] *= (float) g;
    }
    if (info) info->compDb = (float) (-20 * std::log10 (minG));
}

Audio bakeLayers (const std::vector<Layer>& layers, const std::vector<PoolItem>& pool, const Audio* base, bool align, MixInfo* info)
{
    Audio mix; mix.sr = kSR;
    std::vector<float> mixLow;
    std::vector<std::vector<float>> accepted;
    MixInfo mi;
    for (auto& L : layers)
    {
        const Audio* src = nullptr;
        if (L.id == "base") src = base;
        else for (auto& p : pool) if (p.id == L.id) { src = p.audio.get(); break; }
        if (! src || src->size() < 32) continue;
        std::vector<float> x = src->l;
        if (L.reverse) std::reverse (x.begin(), x.end());
        const double step = std::pow (2.0, L.octave / 12.0) / std::max (0.25, L.stretch);
        if (std::fabs (step - 1.0) > 1e-6) x = resampleStep (x, step);
        if (align || L.reverse) { const int s0 = leadSilenceEnd (x.data(), (int) x.size(), kSR); if (s0 > 0 && s0 < (int) x.size() / 2) x.erase (x.begin(), x.begin() + s0); }
        if (x.size() < 32) continue;
        const int fo = std::min ((int) x.size(), 64);
        for (int i = 0; i < fo; ++i) x[x.size() - 1 - (size_t) i] *= (float) i / fo;
        float gain = L.gain; int shift = 0;
        if (! mix.l.empty())
        {
            const auto lx = lowBand (x, kSR, std::min ((int) x.size(), 8820));
            const auto lm = mixLow;
            const int maxLag = (int) (0.0014 * kSR);
            double best = corrAt (lm, lx, 0); int bl = 0;
            for (int lag = -maxLag; lag <= maxLag; ++lag) { const double c = corrAt (lm, lx, lag); if (c > best * 1.05 + 0.001) { best = c; bl = lag; } }
            const double c0 = corrAt (lm, lx, 0);
            if (bl != 0 && best > c0 + 0.02) { shift = bl; ++mi.nudged; }
            if (std::max (c0, best) < -0.15) { for (auto& v : x) v = -v; ++mi.flipped; }
            // duplicate guard
            for (auto& acc : accepted)
            {
                const int n = (int) std::min (acc.size(), x.size());
                double s = 0, ea = 1e-12, eb = 1e-12;
                for (int i = 0; i < n; ++i) { s += (double) acc[(size_t) i] * x[(size_t) i]; ea += (double) acc[(size_t) i] * acc[(size_t) i]; eb += (double) x[(size_t) i] * x[(size_t) i]; }
                if (std::fabs (s / std::sqrt (ea * eb)) > 0.985) { gain = 0; ++mi.dup; break; }
            }
        }
        if (gain <= 0) continue;
        accepted.push_back (x);
        const double th = (clampT ((double) L.pan, -1.0, 1.0) + 1.0) * kPi / 4;
        const float gl = (float) (std::cos (th) * std::sqrt (2.0)) * gain, gr = (float) (std::sin (th) * std::sqrt (2.0)) * gain;
        const int off = std::max (0, shift), need = (int) x.size() + off;
        if ((int) mix.l.size() < need) { mix.l.resize ((size_t) need, 0.f); mix.r.resize ((size_t) need, 0.f); }
        for (size_t i = 0; i < x.size(); ++i) { mix.l[(size_t) off + i] += x[i] * gl; mix.r[(size_t) off + i] += x[i] * gr; }
        mixLow = lowBand (mix.l, kSR, std::min ((int) mix.l.size(), 8820));
    }
    if (mix.l.empty()) { mix.l.assign (64, 0.f); mix.r.assign (64, 0.f); return mix; }
    resonanceSuppress (mix, &mi);
    busCompress (mix, &mi);
    double pk = 0; for (size_t i = 0; i < mix.l.size(); ++i) pk = std::max ({ pk, (double) std::fabs (mix.l[i]), (double) std::fabs (mix.r[i]) });
    if (pk > 1e-6) { const float g = (float) (0.85 / pk); for (auto& v : mix.l) v *= g; for (auto& v : mix.r) v *= g; }
    for (auto* ch : { &mix.l, &mix.r }) for (float& v : *ch) v = softKnee (v);
    if (info) *info = mi;
    return mix;
}
}
