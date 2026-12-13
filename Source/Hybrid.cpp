#include "Core.h"

namespace mutate
{
static float curveAt (const std::vector<float>& c, double u)
{
    if (c.empty()) return 1.f;
    const double p = clampT (u, 0.0, 1.0) * (double) (c.size() - 1);
    const int i = (int) p; const float f = (float) (p - i);
    return c[(size_t) i] * (1 - f) + c[(size_t) std::min ((int) c.size() - 1, i + 1)] * f;
}

float softKnee (float v)
{
    const float a = std::fabs (v), k = 0.6f, r = 0.29f;
    if (a <= k) return v;
    const float o = k + r * std::tanh ((a - k) / r);
    return v < 0 ? -o : o;
}

void partialGains (const Genes& ge, const DNA& dna, const Harmonics& an, int N, std::vector<double>& g)
{
    g.assign ((size_t) N, 0.0);
    for (int k = 1; k <= N; ++k)
    {
        double v = an.pitched && an.N > 0 ? an.envAt (k) : dna.specAt (dna.f0 * k);
        v *= std::pow ((double) k, 0.35 * ge[0]) * (1.0 + 0.22 * ge[0] * std::sin (k * 2.3 + 0.7));
        g[(size_t) k - 1] = std::max (0.0, v);
    }
}

std::shared_ptr<HybridSpec> makeSpec (const Genes& ge, std::shared_ptr<const DNA> dnaP, const Harmonics& an, std::shared_ptr<const Audio> source)
{
    auto sp = std::make_shared<HybridSpec>();
    const DNA& d = *dnaP;
    sp->ge = ge; sp->dna = dnaP; sp->source = source;
    sp->dur = d.envLen; sp->f0 = d.f0;
    sp->tc = clampT (0.03 * std::pow (2.0, -0.5 * ge[5]), 0.012, 0.06);
    sp->tc = std::min (sp->tc, sp->dur * 0.5);
    const double p = clampT (1.0 + 0.6 * ge[5], 0.4, 2.2);
    sp->coreCurve.resize (96);
    for (int i = 0; i < 96; ++i) sp->coreCurve[(size_t) i] = (float) std::pow (0.5 + 0.5 * std::cos (kPi * i / 95.0), p);
    // envelopes
    const int NC = 384;
    sp->bodyCurve.resize (NC); sp->noiseCurve.resize (NC); sp->cutoffEnv.resize (NC);
    const double nTilt = 0.75 - 0.25 * clampT ((double) ge[4], -1.0, 1.0);
    for (int i = 0; i < NC; ++i)
    {
        const double u = (double) i / (NC - 1);
        const double e = d.envAtTime (u * d.envLen);
        sp->bodyCurve[(size_t) i] = (float) (e * d.rmsPeak);
        sp->noiseCurve[(size_t) i] = (float) (std::pow (std::max (e, 0.0), nTilt) * d.rmsPeak);
        const double base = lerpd (d.centroidStart, d.centroidEnd, smooth01 (0, 1, u)) / std::max (60.0, d.centroidHz);
        sp->cutoffEnv[(size_t) i] = (float) clampT (base, 0.25, 4.0);
    }
    // partials
    sp->N = an.pitched ? an.N : 0;
    if (sp->N > 0)
    {
        partialGains (ge, d, an, sp->N, sp->A);
        sp->th.assign ((size_t) sp->N, 0.0);
        const int j = std::min (an.m - 1, (int) std::lround (sp->tc * kSR / an.H));
        for (int k = 1; k <= sp->N; ++k)
        {
            const double z = std::atan2 ((double) an.cim[(size_t) k - 1][(size_t) j], (double) an.cre[(size_t) k - 1][(size_t) j]);
            sp->th[(size_t) k - 1] = z - 2 * kPi * k * d.f0 * sp->tc;
        }
    }
    const double noise = sp->N > 0 ? d.noise : 1.0;
    sp->w = sp->N > 0 ? std::sqrt (std::max (0.0, 1.0 - noise)) : 0.0;
    sp->noiseLevel = clampT (std::sqrt (noise) * std::pow (2.0, 0.8 * ge[4]), 0.0, 3.0);
    sp->grainMix = clampT (0.5 + 0.7 * ge[4], 0.0, 1.0) * (ge[4] > 0.1 ? 1.0 : 0.0);
    sp->anchor = sp->N > 0 ? 0.12 : 0.0;
    // FM
    const double fa = std::fabs ((double) ge[1]);
    if (sp->N > 0 && fa > 0.15)
    {
        sp->fm.on = true;
        sp->fm.ratio = ge[1] > 0 ? 1.4142 + 0.6 * ge[1] : 2.0;
        sp->fm.index = 0.3 + 1.5 * fa;
        sp->fm.level = std::min (0.6, 0.25 * fa);
    }
    // filter
    auto& f = sp->filt;
    const double c = std::max (400.0, d.centroidHz);
    if (ge[3] >= 0)
    {
        f.wLP = 1.0 - clampT (ge[3] * 0.6, 0.0, 1.0); f.wHP = clampT (ge[3] * 0.35, 0.0, 0.5); f.wBP = clampT (ge[3] * 0.4, 0.0, 0.6);
        f.fcLP = std::min (0.45 * kSR, c * 8.0); f.fcBP = c * 1.2; f.fcHP = 150 + c * 0.35 * ge[3];
    }
    else
    {
        f.wLP = 1; f.wBP = 0; f.wHP = 0;
        f.fcLP = clampT (c * 8.0 * std::pow (2.0, 1.6 * ge[3]), 300.0, 0.45 * kSR);
    }
    f.qLP = 0.7 + 0.5 * std::fabs ((double) ge[3]); f.qBP = 1.2; f.envK = 0.7;
    // formants
    for (int i = 0; i < 3; ++i)
        sp->formants.push_back ({ clampT (d.formants[(size_t) i] * std::pow (2.0, 0.35 * ge[2]), 120.0, 12000.0), 2.0 + 5.0 * std::fabs ((double) ge[2]), 3.0 });
    // jitter
    sp->jit.depth = 0.0015 * std::fabs ((double) ge[6]); sp->jit.r1 = 0.35 + 0.3 * ge[6]; sp->jit.r2 = 0.9 + 0.5 * ge[6];
    sp->jit.p1 = 1.3 + ge[6]; sp->jit.p2 = 4.1;
    return sp;
}

void HybridVoice::Bq::set (int type, double f, double q, double gainDb, double sr)
{
    f = clampT (f, 20.0, sr * 0.47);
    const double w = 2 * kPi * f / sr, cs = std::cos (w), sn = std::sin (w), al = sn / (2 * std::max (0.05, q));
    double B0, B1, B2, A0, A1, A2;
    switch (type)
    {
        case 0: B0 = (1 - cs) / 2; B1 = 1 - cs; B2 = B0; A0 = 1 + al; A1 = -2 * cs; A2 = 1 - al; break;
        case 1: B0 = al; B1 = 0; B2 = -al; A0 = 1 + al; A1 = -2 * cs; A2 = 1 - al; break;
        case 2: B0 = (1 + cs) / 2; B1 = -(1 + cs); B2 = B0; A0 = 1 + al; A1 = -2 * cs; A2 = 1 - al; break;
        case 3: { const double A = std::pow (10.0, gainDb / 40); B0 = 1 + al * A; B1 = -2 * cs; B2 = 1 - al * A; A0 = 1 + al / A; A1 = -2 * cs; A2 = 1 - al / A; break; }
        default: B0 = 1 - al; B1 = -2 * cs; B2 = 1 + al; A0 = 1 + al; A1 = -2 * cs; A2 = 1 - al; break;
    }
    b0 = B0 / A0; b1 = B1 / A0; b2 = B2 / A0; a1 = A1 / A0; a2 = A2 / A0;
}

void HybridVoice::start (std::shared_ptr<const HybridSpec> spec, double rate_, double hostSR, bool live, uint32_t seed, bool final, Safety s)
{
    sp = std::move (spec); rate = rate_; sr = hostSR; live_ = live; final_ = final; safety = s;
    pos = 0; bodyPhase = 0; fmPhase = 0; fmModPhase = 0; relOn = false; relGain = 1; ctr = 0;
    Rng r (seed * 2654435761u + 17u);
    const double L = (double) sp->dna->noiseCol.size();
    noisePos = L > 0 ? (double) r.next() * L : 0;
    lfoA = r.next() * 6.28; lfoB = r.next() * 6.28;
    end = sp->dur + 0.01;
    for (auto* b : { &lp, &bp, &hp, &ap1, &ap2 }) { b->z1 = b->z2 = 0; }
    for (auto& b : fmt) b.z1 = b.z2 = 0;
    for (auto& b : tame) b.z1 = b.z2 = 0;
    // single-cycle table by inverse transform
    std::fill (wr.begin(), wr.end(), 0.0); std::fill (wi.begin(), wi.end(), 0.0);
    harmLevel = sp->w;
    if (sp->N > 0)
    {
        const int kmax = std::min (sp->N, (int) std::floor (0.45 * sr / (sp->f0 * rate)));
        for (int k = 1; k <= kmax && k < tableN / 2; ++k)
        {
            const double a = sp->A[(size_t) k - 1] * 0.5, th = sp->th[(size_t) k - 1];
            wr[(size_t) k] = a * std::cos (th); wi[(size_t) k] = -a * std::sin (th);
            wr[(size_t) (tableN - k)] = wr[(size_t) k]; wi[(size_t) (tableN - k)] = -wi[(size_t) k];
        }
        fft (wr.data(), wi.data(), tableN);
        double e = 0;
        for (int i = 0; i < tableN; ++i) e += wr[(size_t) i] * wr[(size_t) i];
        const double g = e > 1e-12 ? 1.0 / std::sqrt (e / tableN) : 0.0;
        for (int i = 0; i < tableN; ++i) table[(size_t) i] = (float) (wr[(size_t) i] * g);
    }
    nFmt = (int) std::min<size_t> (3, sp->formants.size());
    ap1.set (4, 400 + 300 * r.next(), 0.7, 0, sr); ap2.set (4, 1800 + 900 * r.next(), 0.7, 0, sr);
    if (safety.tamed > 0) tame[0].set (0, 9000.0 / (1 + 0.4 * safety.tamed), 0.7, 0, sr);
    updateFilters (0);
    running = true;
}

void HybridVoice::updateFilters (double t)
{
    const auto& f = sp->filt;
    const double m = lerpd (1.0, (double) curveAt (sp->cutoffEnv, t / sp->dur), f.envK);
    lp.set (0, f.fcLP * m, f.qLP, 0, sr);
    bp.set (1, f.fcBP * m, f.qBP, 0, sr);
    hp.set (2, f.fcHP * m, 0.7, 0, sr);
    for (int i = 0; i < nFmt; ++i) fmt[i].set (3, sp->formants[(size_t) i].f, sp->formants[(size_t) i].q, sp->formants[(size_t) i].g, sr);
}

bool HybridVoice::render (float* l, float* r, int n)
{
    if (! running) return false;
    const auto& S = *sp;
    const DNA& d = *S.dna;
    const auto& src = S.source->l;
    const int srcN = (int) src.size();
    const double dt = rate / sr;                     // source seconds per output sample
    const double cycStep = S.f0 * rate / sr;
    const double nStep = rate * kSR / sr;
    const int nl = (int) d.noiseCol.size();
    const double relStep = 1.0 / std::max (1.0, 0.010 * sr);
    const bool fm = S.fm.on && S.N > 0;
    for (int i = 0; i < n; ++i)
    {
        if (pos >= end) { running = false; return false; }
        if ((ctr++ & 15) == 0) updateFilters (pos);
        const double u = pos / S.dur;
        const double jm = 1.0 + S.jit.depth * (std::sin (lfoA + 2 * kPi * S.jit.r1 * 12 * pos) + 0.6 * std::sin (lfoB + 2 * kPi * S.jit.r2 * 12 * pos));
        double y = 0;
        // body
        const float envB = curveAt (S.bodyCurve, u), envN = curveAt (S.noiseCurve, u);
        if (S.N > 0)
        {
            const double fp = bodyPhase - std::floor (bodyPhase) ;
            const double tp = fp * tableN; const int ti = (int) tp; const float tf = (float) (tp - ti);
            const float o = table[(size_t) (ti & (tableN - 1))] * (1 - tf) + table[(size_t) ((ti + 1) & (tableN - 1))] * tf;
            double v = o * harmLevel;
            if (S.anchor > 0) v += S.anchor * std::sin (2 * kPi * bodyPhase);
            if (fm)
            {
                const double c = 2 * kPi * bodyPhase;
                v += S.fm.level * std::sin (c + S.fm.index * std::sin (S.fm.ratio * c));
            }
            y += v * envB;
        }
        if (nl > 0 && S.noiseLevel > 0)
        {
            const int a = ((int) noisePos) % nl; const float f = (float) (noisePos - std::floor (noisePos));
            auto rd = [&] (const std::vector<float>& v) { return v[(size_t) a] * (1 - f) + v[(size_t) ((a + 1) % nl)] * f; };
            const float c = rd (d.noiseCol), g = rd (d.noiseGrain);
            y += (c + (g - c) * S.grainMix) * S.noiseLevel * envN;
        }
        const float in = (float) y;
        float b = (float) (S.filt.wLP * lp.tick (in) + S.filt.wBP * bp.tick (in) + S.filt.wHP * hp.tick (in));
        for (int k = 0; k < nFmt; ++k) b = fmt[k].tick (b);
        // transient core hand-over
        double cw = 0;
        if (pos < S.tc) cw = curveAt (S.coreCurve, pos / S.tc);
        float s = (float) ((1.0 - cw) * b);
        if (cw > 0)
        {
            const double p = pos * kSR; const int a = (int) p; const float f = (float) (p - a);
            const float s0 = a < srcN ? src[(size_t) a] : 0.f, s1 = a + 1 < srcN ? src[(size_t) a + 1] : 0.f;
            s += (float) cw * (s0 + (s1 - s0) * f);
        }
        const double tail = S.dur + 0.01 - pos;
        if (tail < 0.005) s *= (float) std::max (0.0, tail / 0.005);
        float rel = 1.f;
        if (relOn) { relGain -= relStep; if (relGain <= 0) { running = false; return false; } rel = (float) relGain; }
        s *= rel;
        if (final_ && safety.tamed > 0) s = tame[0].tick (s);
        const float ap = ap2.tick (ap1.tick (s));
        float sl = s, sr2 = s + 0.5f * (ap - s);
        if (final_) { sl = softKnee (sl * safety.gain); sr2 = softKnee (sr2 * safety.gain); }   // limit AFTER stereo widening
        l[i] += sl; r[i] += sr2;
        pos += dt; bodyPhase += cycStep * jm; noisePos += nStep;
        if (noisePos >= nl && nl > 0) noisePos -= nl;
    }
    return true;
}

Safety safetyLimit (Audio& a, const std::vector<float>& ref, float maxGain)
{
    Safety s;
    auto rms = [] (const std::vector<float>& v, const std::vector<float>* v2)
    {
        double e = 0; size_t c = 0;
        for (float x : v) { e += (double) x * x; ++c; }
        if (v2) for (float x : *v2) { e += (double) x * x; ++c; }
        return std::sqrt (e / std::max<size_t> (1, c));
    };
    const double ra = rms (ref, nullptr);
    double ro = rms (a.l, a.stereo() ? &a.r : nullptr);
    if (ro < 1e-9) return s;
    s.gain = (float) clampT (ra / ro, 0.25, (double) maxGain);
    for (auto* ch : { &a.l, &a.r }) for (float& x : *ch) x *= s.gain;
    size_t over = 0, tot = 0;
    for (auto* ch : { &a.l, &a.r }) for (float x : *ch) { ++tot; if (std::fabs (x) > 0.6f) ++over; }
    s.bentFraction = (float) over / (float) std::max<size_t> (1, tot);
    if (s.bentFraction > 0.01f)
    {
        s.tamed = 1;
        const float c = (float) std::exp (-2 * kPi * 9000.0 / 1.4 / a.sr);
        for (auto* ch : { &a.l, &a.r }) { float z1 = 0, z2 = 0; for (float& x : *ch) { z1 = (1 - c) * x + c * z1; z2 = (1 - c) * z1 + c * z2; x = z2; } }
    }
    for (auto* ch : { &a.l, &a.r }) for (float& x : *ch) x = softKnee (x);
    return s;
}

Audio bakeHybrid (const std::shared_ptr<const HybridSpec>& spec, double rate, double outSR, Safety* safetyOut, const std::vector<float>& ref)
{
    HybridVoice v;
    v.start (spec, rate, outSR, false, 1u, false, Safety {});
    const int n = (int) std::ceil ((spec->dur + 0.012) / rate * outSR) + 8;
    Audio a; a.sr = outSR; a.l.assign ((size_t) n, 0.f); a.r.assign ((size_t) n, 0.f);
    v.render (a.l.data(), a.r.data(), n);
    Safety s = safetyLimit (a, ref);
    if (safetyOut) *safetyOut = s;
    return a;
}
}
