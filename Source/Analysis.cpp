#include "Core.h"

namespace mutate
{
void fft (double* re, double* im, int n)
{
    for (int i = 1, j = 0; i < n; ++i)
    {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { std::swap (re[i], re[j]); std::swap (im[i], im[j]); }
    }
    for (int len = 2; len <= n; len <<= 1)
    {
        const double ang = -2.0 * kPi / len, wr = std::cos (ang), wi = std::sin (ang);
        const int half = len >> 1;
        for (int i = 0; i < n; i += len)
        {
            double cr = 1, ci = 0;
            for (int k = 0; k < half; ++k)
            {
                const int a = i + k, b = a + half;
                const double tr = re[b] * cr - im[b] * ci, ti = re[b] * ci + im[b] * cr;
                re[b] = re[a] - tr; im[b] = im[a] - ti; re[a] += tr; im[a] += ti;
                const double nr = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = nr;
            }
        }
    }
}

double peakOf (const std::vector<float>& x) { float m = 0; for (float v : x) m = std::max (m, std::fabs (v)); return m; }

int leadSilenceEnd (const float* x, int n, double sr)
{
    const int hop = std::max (16, (int) (sr * 0.002)), frames = n / hop;
    if (frames < 2) return 0;
    std::vector<float> rms ((size_t) frames);
    float pk = 0;
    for (int f = 0; f < frames; ++f)
    {
        double s = 0;
        for (int i = f * hop; i < (f + 1) * hop; ++i) s += (double) x[i] * x[i];
        rms[(size_t) f] = (float) std::sqrt (s / hop);
        pk = std::max (pk, rms[(size_t) f]);
    }
    float floorv = 1e9f;
    for (int f = 0; f < std::min (frames, 20); ++f) floorv = std::min (floorv, rms[(size_t) f]);
    const float thr = std::max (0.01f * pk, 4.0f * floorv);
    int f0 = 0;
    while (f0 < frames && rms[(size_t) f0] < thr) ++f0;
    if (f0 >= frames) return 0;
    int idx = std::max (0, (f0 - 1) * hop);
    float pkw = 0;
    for (int i = idx; i < std::min (n, idx + 3 * hop); ++i) pkw = std::max (pkw, std::fabs (x[i]));
    while (idx < n - 1 && std::fabs (x[idx]) < 0.04f * pkw) ++idx;
    for (int i = idx, lim = std::max (1, idx - 48); i > lim; --i) if (x[i - 1] * x[i] <= 0) { idx = i; break; }
    return idx;
}

static double periodAt (const float* x, int n, double sr, int start, float& corr)
{
    const int W = std::min (4096, n - start);
    corr = 0;
    if (W < 768) return 0;
    const int lagMin = std::max (8, (int) (sr / 1500)), lagMax = std::min ((int) (sr / 40), W / 2);
    const int L = W - lagMax;
    if (L < 256 || lagMax <= lagMin + 2) return 0;
    const float* p = x + start;
    double e0 = 0;
    for (int i = 0; i < L; ++i) e0 += (double) p[i] * p[i];
    if (e0 < 1e-9) return 0;
    std::vector<double> r ((size_t) lagMax + 2, 0.0);
    double best = -1;
    for (int lag = lagMin; lag <= lagMax; ++lag)
    {
        double s = 0, e1 = 0;
        for (int i = 0; i < L; ++i) { s += (double) p[i] * p[i + lag]; e1 += (double) p[i + lag] * p[i + lag]; }
        r[(size_t) lag] = s / std::sqrt (e0 * e1 + 1e-12);
        best = std::max (best, r[(size_t) lag]);
    }
    int pick = -1;
    for (int lag = lagMin + 1; lag < lagMax; ++lag)             // first strong local maximum: avoids octave-down errors
        if (r[(size_t) lag] >= 0.88 * best && r[(size_t) lag] >= r[(size_t) lag - 1] && r[(size_t) lag] > r[(size_t) lag + 1]) { pick = lag; break; }
    if (pick < 0) return 0;
    const double a = r[(size_t) pick - 1], b = r[(size_t) pick], c = r[(size_t) pick + 1], den = a - 2 * b + c;
    const double off = std::fabs (den) > 1e-12 ? 0.5 * (a - c) / den : 0.0;
    corr = (float) b;
    return pick + clampT (off, -0.5, 0.5);
}
double estimatePeriod (const float* x, int n, double sr, float& corr)
{
    double bestP = 0; corr = 0;
    for (double frac : { 0.0, 0.02, 0.08, 0.2 })
    {
        float c = 0;
        const double p = periodAt (x, n, sr, (int) (frac * sr), c);
        if (p > 0 && c > corr) { corr = c; bestP = p; }
    }
    return bestP;
}

std::vector<float> resampleStep (const std::vector<float>& x, double step)
{
    const int n = (int) x.size(), out = (int) std::floor ((n - 2) / step);
    std::vector<float> y ((size_t) std::max (0, out));
    auto at = [&] (int i) { return x[(size_t) clampT (i, 0, n - 1)]; };
    for (int j = 0; j < out; ++j)
    {
        const double p = j * step; const int i = (int) p; const float f = (float) (p - i);
        const float y0 = at (i - 1), y1 = at (i), y2 = at (i + 1), y3 = at (i + 2);
        y[(size_t) j] = y1 + 0.5f * f * (y2 - y0 + f * (2 * y0 - 5 * y1 + 4 * y2 - y3 + f * (3 * (y1 - y2) + y3 - y0)));
    }
    return y;
}

Conformed conformToC (const float* x, int n, double sr, bool skipTune, double maxSec)
{
    Conformed c;
    const int s0 = skipTune ? 0 : leadSilenceEnd (x, n, sr);
    int len = std::min (n - s0, (int) (maxSec * sr));
    std::vector<float> v (x + s0, x + s0 + std::max (0, len));
    if (v.size() < 64) { c.data = v; return c; }
    // 5 ms of de-click at the front
    const int fadeIn = (int) (0.0004 * sr);
    for (int i = 0; i < fadeIn && i < (int) v.size(); ++i) v[(size_t) i] *= (float) i / fadeIn;
    float corr = 0;
    double P = estimatePeriod (v.data(), (int) v.size(), sr, corr);
    double ratio = sr / kSR;                       // input samples per output sample at unchanged pitch
    c.rootMidi = 60;
    if (P > 0 && corr > 0.55f)
    {
        c.pitched = true;
        const double f = sr / P, midi = 69.0 + 12.0 * std::log2 (f / 440.0);
        double target = 12.0 * std::round (midi / 12.0);
        double delta = target - midi;
        if (skipTune) delta = 0;
        c.deltaSt = delta;
        c.rootMidi = (int) clampT (target, 24.0, 96.0);
        ratio *= std::pow (2.0, delta / 12.0);
        c.period = P / ratio;                      // samples at kSR after resampling
    }
    c.data = (std::fabs (ratio - 1.0) < 1e-6) ? v : resampleStep (v, ratio);
    if (! c.pitched) c.period = 0;
    const double pk = peakOf (c.data);
    if (pk > 1e-6) { const float g = (float) (0.89 / pk); for (float& s : c.data) s *= g; }
    const int fo = std::min ((int) c.data.size(), (int) (0.005 * kSR));
    for (int i = 0; i < fo; ++i) c.data[c.data.size() - 1 - (size_t) i] *= (float) i / fo;
    return c;
}

// ---------------------------------------------------------------------------------------------------- harmonic tracker
double Harmonics::envAt (double kk) const
{
    if (kk <= 1) return Es[0];
    if (kk >= N) return Es[(size_t) N - 1] * std::exp (-0.15 * (kk - N));
    const int k0 = (int) std::floor (kk);
    const double t = kk - k0;
    return std::exp ((1 - t) * std::log (Es[(size_t) k0 - 1]) + t * std::log (Es[(size_t) k0]));
}

Harmonics analyzeHarmonics (const std::vector<float>& xs, double P, bool pitched)
{
    Harmonics h;
    if (! pitched || P <= 0) return h;
    const int n = (int) xs.size();
    h.pitched = true; h.f0 = kSR / P;
    h.N = clampT ((int) std::floor ((0.45 * kSR) / h.f0), 4, 48);
    h.m = (int) std::ceil ((double) n / h.H) + 1;
    const int Pi = std::max (8, (int) std::lround (P)), lo = Pi >> 1, hi = Pi - 1 - lo;
    std::vector<double> zr ((size_t) n), zi ((size_t) n), cs ((size_t) n + 1), tmp ((size_t) n);
    auto box = [&] (std::vector<double>& a)
    {
        cs[0] = 0;
        for (int i = 0; i < n; ++i) cs[(size_t) i + 1] = cs[(size_t) i] + a[(size_t) i];
        for (int i = 0; i < n; ++i) tmp[(size_t) i] = (cs[(size_t) std::min (n, i + hi + 1)] - cs[(size_t) std::max (0, i - lo)]) / Pi;
        a = tmp;
    };
    double total = 0, harmEnergy = 0;
    for (float v : xs) total += (double) v * v;
    h.E.assign ((size_t) h.N, 0.0);
    for (int k = 1; k <= h.N; ++k)
    {
        const double w = 2 * kPi * k * h.f0 / kSR, c = std::cos (w), s = std::sin (w);
        double cr = 1, ci = 0;
        for (int i = 0; i < n; ++i)
        {
            zr[(size_t) i] = xs[(size_t) i] * cr; zi[(size_t) i] = -xs[(size_t) i] * ci;
            const double nr = cr * c - ci * s; ci = cr * s + ci * c; cr = nr;
            if ((i & 4095) == 4095) { const double r = std::hypot (cr, ci); cr /= r; ci /= r; }
        }
        box (zr); box (zi); box (zr); box (zi);
        std::vector<float> re ((size_t) h.m), im ((size_t) h.m);
        double e = 0;
        for (int j = 0; j < h.m; ++j)
        {
            const int i = std::min (n - 1, j * h.H);
            re[(size_t) j] = (float) zr[(size_t) i]; im[(size_t) j] = (float) zi[(size_t) i];
            e += 4 * (zr[(size_t) i] * zr[(size_t) i] + zi[(size_t) i] * zi[(size_t) i]);
        }
        h.cre.push_back (std::move (re)); h.cim.push_back (std::move (im));
        h.E[(size_t) k - 1] = std::sqrt (e / h.m);
        harmEnergy += (e / h.m) * 0.5 * n;
    }
    h.Es.assign ((size_t) h.N, 0.0);
    for (int k = 0; k < h.N; ++k)
    {
        double s = 0, w = 0;
        for (int d = -2; d <= 2; ++d)
        {
            const int j = k + d;
            if (j < 0 || j >= h.N) continue;
            const double wt = 3 - std::abs (d);
            s += wt * std::log (h.E[(size_t) j] + 1e-6); w += wt;
        }
        h.Es[(size_t) k] = std::exp (s / w);
    }
    h.noise = clampT (1.0 - harmEnergy / (total + 1e-12), 0.0, 1.0);
    return h;
}

// ------------------------------------------------------------------------------------------------------------- DNA
double DNA::specAt (double f) const
{
    const double u = clampT (std::log (f / 60.0) / std::log ((sr * 0.45) / 60.0) * kBands - 0.5, 0.0, (double) kBands - 1);
    const int i = (int) std::floor (u);
    const double t = u - i, a = bands[(size_t) i], b = bands[(size_t) std::min (kBands - 1, i + 1)];
    return std::exp ((1 - t) * std::log (a) + t * std::log (b));
}
double DNA::envAtTime (double t) const
{
    if (t < 0) return env[0];
    const double u = (t / envLen) * kEnvPts - 0.5;
    if (u >= kEnvPts - 1) return t > envLen ? 0.0 : env[kEnvPts - 1];
    const int i = std::max (0, (int) std::floor (u));
    const double f = clampT (u - i, 0.0, 1.0);
    return env[(size_t) i] * (1 - f) + env[(size_t) std::min (kEnvPts - 1, i + 1)] * f;
}

DNA extractDNA (const std::vector<float>& x, const Harmonics& an, int rootMidi)
{
    DNA d;
    const int n = (int) x.size();
    const double sr = kSR;
    d.sr = sr; d.dur = n / sr; d.pitched = an.pitched;
    d.f0 = an.pitched ? an.f0 : midiHz (rootMidi);
    const int hop = std::max (16, (int) std::lround (sr * 0.005)), frames = std::max (1, n / hop);
    std::vector<float> env5 ((size_t) frames);
    float pk = 1e-9f;
    for (int f = 0; f < frames; ++f)
    {
        double s = 0;
        for (int i = f * hop; i < (f + 1) * hop && i < n; ++i) s += (double) x[(size_t) i] * x[(size_t) i];
        env5[(size_t) f] = (float) std::sqrt (s / hop); pk = std::max (pk, env5[(size_t) f]);
    }
    int last = frames - 1;
    while (last > 0 && env5[(size_t) last] < 0.01f * pk) --last;
    const int used = last + 1;
    d.envLen = std::max (0.05, used * hop / sr);
    for (int i = 0; i < kEnvPts; ++i)
    {
        const int a = (int) std::floor ((double) i * used / kEnvPts), b = std::max (a + 1, (int) std::floor ((double) (i + 1) * used / kEnvPts));
        double s = 0;
        for (int f = a; f < b; ++f) s += env5[(size_t) std::min (f, frames - 1)];
        d.env[(size_t) i] = (float) (s / (b - a) / pk);
    }
    d.rmsPeak = pk;
    // attack / decay / crest
    {
        int a = 0, pf = 0; float mx = 0;
        for (int f = 0; f < frames; ++f) if (env5[(size_t) f] > mx) { mx = env5[(size_t) f]; pf = f; }
        while (a < frames && env5[(size_t) a] < 0.9f * mx) ++a;
        int dd = pf; while (dd < frames && env5[(size_t) dd] > 0.1f * mx) ++dd;
        d.attackMs = a * 5.0; d.decayMs = std::max (20.0, (dd - pf) * 5.0);
        float pa = 0; double e30 = 0; const int n30 = std::min (n, (int) (sr * 0.03));
        for (int i = 0; i < n30; ++i) { pa = std::max (pa, std::fabs (x[(size_t) i])); e30 += (double) x[(size_t) i] * x[(size_t) i]; }
        d.crest = pa / (std::sqrt (e30 / std::max (1, n30)) + 1e-9);
        double s = 0; int c = 0;
        for (int i = (int) (kEnvPts * 0.3); i < (int) (kEnvPts * 0.5); ++i) { s += d.env[(size_t) i]; ++c; }
        d.sustain = c ? s / c : 0;
    }
    // spectrum frames
    const int W = 2048, nFr = 20;
    std::vector<double> win ((size_t) W), avg ((size_t) W / 2, 0.0), re ((size_t) W), im ((size_t) W);
    for (int i = 0; i < W; ++i) { const double a = 2 * kPi * i / (W - 1); win[(size_t) i] = 0.42 - 0.5 * std::cos (a) + 0.08 * std::cos (2 * a); }
    const int span = std::max (0, std::min (n, (int) std::lround (d.envLen * sr)) - W);
    std::vector<double> cents, wts;
    for (int fr = 0; fr < nFr; ++fr)
    {
        const int p0 = (int) std::lround ((double) fr * span / (nFr - 1));
        double e = 0;
        for (int i = 0; i < W; ++i) { const double v = (p0 + i < n ? x[(size_t) (p0 + i)] : 0.0) * win[(size_t) i]; re[(size_t) i] = v; im[(size_t) i] = 0; e += v * v; }
        if (e < 1e-10) continue;
        fft (re.data(), im.data(), W);
        double num = 0, den = 0; const double w = std::sqrt (e);
        for (int b = 1; b < W / 2; ++b) { const double m = std::hypot (re[(size_t) b], im[(size_t) b]); avg[(size_t) b] += m * w; num += b * m; den += m; }
        cents.push_back (num / (den + 1e-12) * sr / W); wts.push_back (w);
    }
    const double binHz = sr / W;
    double num = 0, den = 0;
    for (int b = 1; b < W / 2; ++b) { num += b * avg[(size_t) b]; den += avg[(size_t) b]; }
    d.centroidHz = clampT (num / (den + 1e-12) * sr / W, 60.0, sr * 0.45);
    auto wmean = [&] (size_t a, size_t b)
    {
        double s = 0, c = 0;
        for (size_t i = a; i < b && i < cents.size(); ++i) { s += cents[i] * wts[i]; c += wts[i]; }
        return c > 0 ? s / c : d.centroidHz;
    };
    d.centroidStart = wmean (0, std::max<size_t> (1, (size_t) std::lround (cents.size() * 0.25)));
    d.centroidEnd = wmean ((size_t) (cents.size() * 0.55), cents.size());
    d.brightnessFall = d.centroidStart / std::max (60.0, d.centroidEnd);
    // 24 bands
    const double lo = 60.0, hi = sr * 0.45;
    double bmax = 1e-12;
    for (int i = 0; i < kBands; ++i)
    {
        const double a = lo * std::pow (hi / lo, (double) i / kBands), b = lo * std::pow (hi / lo, (double) (i + 1) / kBands);
        d.bandHz[(size_t) i] = std::sqrt (a * b);
        double s = 0; int c = 0;
        const int k0 = std::max (1, (int) std::floor (a / binHz)), k1 = std::min (W / 2 - 1, std::max ((int) std::floor (a / binHz), (int) std::floor (b / binHz)));
        for (int k = k0; k <= k1; ++k) { s += avg[(size_t) k] * avg[(size_t) k]; ++c; }
        d.bands[(size_t) i] = std::sqrt (s / std::max (1, c)); bmax = std::max (bmax, d.bands[(size_t) i]);
    }
    for (auto& b : d.bands) b = std::max (b / bmax, 1e-4);
    // formants
    std::array<double, kBands> sm {};
    for (int i = 0; i < kBands; ++i) sm[(size_t) i] = (std::log (d.bands[(size_t) std::max (0, i - 1)]) + 2 * std::log (d.bands[(size_t) i]) + std::log (d.bands[(size_t) std::min (kBands - 1, i + 1)])) / 4;
    std::vector<int> cand;
    for (int i = 1; i < kBands - 1; ++i) if (sm[(size_t) i] >= sm[(size_t) i - 1] && sm[(size_t) i] > sm[(size_t) i + 1] && d.bandHz[(size_t) i] > 150 && d.bandHz[(size_t) i] < 9000) cand.push_back (i);
    std::sort (cand.begin(), cand.end(), [&] (int a, int b) { return sm[(size_t) a] > sm[(size_t) b]; });
    std::vector<double> fm;
    std::vector<int> pick;
    for (int i : cand)
    {
        bool ok = true; for (int j : pick) if (std::abs (i - j) < 3) ok = false;
        if (ok && pick.size() < 3) pick.push_back (i);
    }
    for (int i : pick) fm.push_back (d.bandHz[(size_t) i]);
    for (double dflt : { 500.0, 1500.0, 3200.0 }) if (fm.size() < 3) fm.push_back (dflt);
    std::sort (fm.begin(), fm.end());
    for (int i = 0; i < 3; ++i) d.formants[(size_t) i] = fm[(size_t) i];
    // harmonic / noise ratio
    double lsum = 0, asum = 0;
    for (double b : d.bands) { lsum += std::log (b); asum += b; }
    d.flatness = std::exp (lsum / kBands) / (asum / kBands);
    d.noise = an.pitched ? clampT (an.noise, 0.002, 0.98) : clampT (0.45 + d.flatness * 1.1, 0.5, 0.98);
    d.hnrDb = 10 * std::log10 ((1 - d.noise) / d.noise);
    // seed-coloured noise loops
    const int L = 32768;
    Rng rng ((uint32_t) std::lround (d.centroidHz) * 31u + 7u);
    std::vector<double> nr ((size_t) L, 0.0), ni ((size_t) L, 0.0);
    for (int k = 1; k < L / 2; ++k)
    {
        const double f = (double) k * sr / L;
        const double m = f < 40 ? 0 : (f > sr * 0.45 ? 0 : d.specAt (std::max (60.0, f)));
        const double ph = rng.next() * 2 * kPi;
        nr[(size_t) k] = m * std::cos (ph); ni[(size_t) k] = m * std::sin (ph);
        nr[(size_t) (L - k)] = nr[(size_t) k]; ni[(size_t) (L - k)] = -ni[(size_t) k];
    }
    fft (nr.data(), ni.data(), L);
    d.noiseCol.resize ((size_t) L); d.noiseGrain.resize ((size_t) L);
    double e = 0;
    for (int i = 0; i < L; ++i) { d.noiseCol[(size_t) i] = (float) nr[(size_t) i]; e += nr[(size_t) i] * nr[(size_t) i]; }
    const float g0 = (float) (1.0 / std::sqrt (e / L + 1e-18));
    for (auto& v : d.noiseCol) v *= g0;
    std::vector<float> gate ((size_t) L, 0.f);
    for (int p = 0; p < L; p += (int) std::lround (sr * 0.007))
    {
        const int len = (int) std::lround (sr * (0.006 + 0.024 * rng.next())), off = (int) std::lround (p + (rng.next() - 0.5) * sr * 0.006);
        for (int i = 0; i < len; ++i) gate[(size_t) ((((off + i) % L) + L) % L)] += (float) (0.5 - 0.5 * std::cos (2 * kPi * i / len));
    }
    e = 0;
    for (int i = 0; i < L; ++i) { d.noiseGrain[(size_t) i] = d.noiseCol[(size_t) i] * std::min (1.6f, gate[(size_t) i]); e += (double) d.noiseGrain[(size_t) i] * d.noiseGrain[(size_t) i]; }
    const float g1 = (float) (1.0 / std::sqrt (e / L + 1e-18));
    for (auto& v : d.noiseGrain) v *= g1;
    d.noiseLoopSeconds = L / sr;
    return d;
}

// ------------------------------------------------------------------------------------------------------------ genome
const std::array<GeneInfo, kGenes> kGeneInfo = { {
    { "spread", "harmonic partials", 0.04, "wide partials", "focused partials" },
    { "fm", "FM / inharmonic ratio", 0.12, "metallic FM", "warm FM" },
    { "formant", "formant contour", 0.08, "formants up", "formants down" },
    { "filter", "filter contour", 0.10, "band -> high-pass", "darker low-pass" },
    { "noise", "noise / air balance", 0.14, "airy - grainy", "cleaner" },
    { "transient", "transient contour", 0.06, "snappier", "softer" },
    { "jitter", "micro-modulation", 0.20, "breathy flutter", "slow drift" } } };

std::vector<Genes> geneDirs (uint32_t seed, int n)
{
    Rng rng (seed * 977u + 13u);
    std::vector<Genes> dirs ((size_t) n);
    auto norm = [] (Genes& v) { double l = 0; for (float x : v) l += x * x; l = std::sqrt (l); if (l < 1e-9) l = 1; for (float& x : v) x = (float) (x / l); };
    for (auto& v : dirs) { for (float& x : v) x = rng.gauss(); norm (v); }
    for (int it = 0; it < 80; ++it)
    {
        auto prev = dirs;
        for (int i = 0; i < n; ++i)
        {
            Genes push {};
            for (int j = 0; j < n; ++j)
            {
                if (i == j) continue;
                double d = 0.05;
                for (int k = 0; k < kGenes; ++k) d += (prev[(size_t) i][(size_t) k] - prev[(size_t) j][(size_t) k]) * (prev[(size_t) i][(size_t) k] - prev[(size_t) j][(size_t) k]);
                for (int k = 0; k < kGenes; ++k) push[(size_t) k] += (float) ((prev[(size_t) i][(size_t) k] - prev[(size_t) j][(size_t) k]) / (d * d));
            }
            for (int k = 0; k < kGenes; ++k) dirs[(size_t) i][(size_t) k] = prev[(size_t) i][(size_t) k] + 0.04f * push[(size_t) k];
            norm (dirs[(size_t) i]);
        }
    }
    return dirs;
}
Genes offsetsFor (const Genes& dir, double t, double phase)
{
    Genes o {};
    for (int j = 0; j < kGenes; ++j)
    {
        const double th = kGeneInfo[(size_t) j].th;
        const double v = dir[(size_t) j] * 3.6 * std::pow (t, 1.3) * smooth01 (th, th + 0.3, t) * (1 + 0.22 * std::sin (6 * t * (j + 1) + phase));
        o[(size_t) j] = (float) clampT (v, -1.7, 1.7);
    }
    return o;
}
std::string geneTag (const Genes& off)
{
    std::vector<std::pair<float, int>> top;
    for (int j = 0; j < kGenes; ++j) if (std::fabs (off[(size_t) j]) > 0.08f) top.push_back ({ std::fabs (off[(size_t) j]), j });
    std::sort (top.begin(), top.end(), [] (auto& a, auto& b) { return a.first > b.first; });
    if (top.empty()) return "near the seed";
    std::string s;
    for (size_t i = 0; i < std::min<size_t> (2, top.size()); ++i)
    {
        const int j = top[i].second;
        if (i) s += " - ";
        s += off[(size_t) j] >= 0 ? kGeneInfo[(size_t) j].up : kGeneInfo[(size_t) j].down;
    }
    return s;
}
}   // namespace mutate
