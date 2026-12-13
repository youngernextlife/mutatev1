// Mutate core: plain C++17, no JUCE. Everything the sound engine needs (analysis, genome, hybrid voice, layer combiner).
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace mutate
{
constexpr double kSR = 44100.0;      // all stored one-shots live at 44.1 kHz
constexpr double kPi = 3.14159265358979323846;
constexpr int kGenes = 7;
using Genes = std::array<float, kGenes>;

template <class T> inline T clampT (T v, T a, T b) { return std::min (b, std::max (a, v)); }
inline double lerpd (double a, double b, double t) { return a + (b - a) * t; }
inline double smooth01 (double a, double b, double x) { double t = clampT ((x - a) / (b - a), 0.0, 1.0); return t * t * (3 - 2 * t); }
inline double sat (double x, double k = 1.6) { return 1.0 - std::exp (-k * std::max (0.0, x)); }
inline double midiHz (double m) { return 440.0 * std::pow (2.0, (m - 69.0) / 12.0); }

struct Rng
{
    uint32_t s;
    explicit Rng (uint32_t seed) : s (seed) {}
    float next()
    {
        s += 0x6D2B79F5u; uint32_t t = s;
        t = (t ^ (t >> 15)) * (t | 1u);
        t ^= t + ((t ^ (t >> 7)) * (t | 61u));
        return (float) ((t ^ (t >> 14)) / 4294967296.0);
    }
    float gauss() { float u = std::max (next(), 1e-7f), v = next(); return std::sqrt (-2.0f * std::log (u)) * std::cos (6.2831853f * v); }
};

/** Mono or stereo audio at `sr`. */
struct Audio
{
    std::vector<float> l, r;
    double sr = kSR;
    int size() const { return (int) l.size(); }
    bool stereo() const { return ! r.empty(); }
    double seconds() const { return size() / sr; }
    const std::vector<float>& right() const { return r.empty() ? l : r; }
};

void fft (double* re, double* im, int n);   // in place, n a power of two

// ---------------------------------------------------------------------------------------------------------- analysis
struct Conformed
{
    std::vector<float> data;
    double period = 0;       // samples at kSR
    bool pitched = false;
    int rootMidi = 60;       // the C it was tuned to (MIDI 60 = C3)
    double deltaSt = 0;
};
int leadSilenceEnd (const float* x, int n, double sr);
double estimatePeriod (const float* x, int n, double sr, float& corr);
/** Universal intake: trim leading silence, find the root pitch, transpose to the nearest C, normalise. */
Conformed conformToC (const float* x, int n, double sr, bool skipTune = false, double maxSec = 6.0);
std::vector<float> resampleStep (const std::vector<float>& x, double step);   // reads the input `step` samples per output sample
double peakOf (const std::vector<float>& x);

struct Harmonics
{
    bool pitched = false;
    int N = 0, H = 16, m = 0;
    double f0 = 0, sr = kSR, noise = 0.5;
    std::vector<std::vector<float>> cre, cim;   // [k-1][j] complex amplitude every H samples
    std::vector<double> E, Es;
    double envAt (double kk) const;             // spectral envelope at a continuous harmonic number
};
Harmonics analyzeHarmonics (const std::vector<float>& x, double period, bool pitched);

constexpr int kEnvPts = 48, kBands = 24;
struct DNA
{
    double sr = kSR, dur = 0, f0 = 130.8;
    bool pitched = false;
    double centroidHz = 1000, centroidStart = 1000, centroidEnd = 1000, brightnessFall = 1, noise = 0.5, hnrDb = 0, flatness = 0.3;
    double attackMs = 0, decayMs = 100, sustain = 0, crest = 1, envLen = 0.1, rmsPeak = 0.1;
    std::array<float, kEnvPts> env {};
    std::array<double, kBands> bandHz {}, bands {};
    std::array<double, 3> formants { 500, 1500, 3200 };
    std::vector<float> noiseCol, noiseGrain;    // loops coloured like the seed (RMS 1)
    double noiseLoopSeconds = 0;
    double specAt (double f) const;
    double envAtTime (double t) const;
};
DNA extractDNA (const std::vector<float>& x, const Harmonics& an, int rootMidi);

// ------------------------------------------------------------------------------------------------------------ genome
struct GeneInfo { const char* id; const char* name; double th; const char* up; const char* down; };
extern const std::array<GeneInfo, kGenes> kGeneInfo;
constexpr double kTMax = 1.25;
std::vector<Genes> geneDirs (uint32_t seed, int n = 8);
Genes offsetsFor (const Genes& dir, double t, double phase);
std::string geneTag (const Genes& off);

// -------------------------------------------------------------------------------------------------------- hybrid voice
struct HybridSpec
{
    Genes ge {};
    double dur = 0, tc = 0.03, f0 = 130.8;
    std::vector<float> coreCurve, bodyCurve, noiseCurve, cutoffEnv;
    int N = 0;
    std::vector<double> A, th;
    double w = 0, anchor = 0, grainMix = 0, noiseLevel = 0, offset = 0;
    struct Filt { double wLP = 1, wBP = 0, wHP = 0, qLP = 0.7, fcLP = 8000, fcBP = 2000, qBP = 1, fcHP = 500, envK = 0; } filt;
    struct Fm { bool on = false; double ratio = 2, index = 0, level = 0; } fm;
    struct Fmt { double f, g, q; };
    std::vector<Fmt> formants;
    struct Jit { double depth = 0, r1 = 0.35, r2 = 0.9, p1 = 0, p2 = 0; } jit;
    std::shared_ptr<const DNA> dna;
    std::shared_ptr<const Audio> source;     // the (mono, C-tuned) seed: its first `tc` seconds are the transient core
};
std::shared_ptr<HybridSpec> makeSpec (const Genes& ge, std::shared_ptr<const DNA> dna, const Harmonics& an, std::shared_ptr<const Audio> source);
void partialGains (const Genes& ge, const DNA& dna, const Harmonics& an, int N, std::vector<double>& g);

struct Safety { float gain = 1.0f; int tamed = 0; float bentFraction = 0; };
Safety safetyLimit (Audio& a, const std::vector<float>& refMono, float maxGain = 2.8f);   // measures against the seed, applies in place
float softKnee (float v);

/** One streaming note of the hybrid voice. The same code renders the node previews offline and plays live keys. */
class HybridVoice
{
public:
    void start (std::shared_ptr<const HybridSpec> spec, double rate, double hostSR, bool live, uint32_t seed, bool final, Safety safety);
    /** Adds into l/r. Returns false once the note has ended. */
    bool render (float* l, float* r, int n);
    bool active() const { return running; }
    void kill() { running = false; }
    void release() { relOn = true; }          // key up: 10 ms fade then the voice ends
    HybridVoice() { table.resize (2048); wr.resize (2048); wi.resize (2048); }
private:
    struct Bq
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        void set (int type, double f, double q, double gainDb, double sr);   // 0 lp 1 bp 2 hp 3 peak 4 allpass
        float tick (float x) { double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return (float) y; }
    };
    std::shared_ptr<const HybridSpec> sp;
    bool running = false, final_ = false, live_ = false;
    double rate = 1, sr = kSR, pos = 0, bodyPhase = 0, fmPhase = 0, fmModPhase = 0, noisePos = 0, lfoA = 0, lfoB = 0, end = 0;
    std::vector<float> table;
    std::vector<double> wr, wi;
    int tableN = 2048;
    bool relOn = false;
    double relGain = 1;
    double harmLevel = 1;
    Bq lp, bp, hp, fmt[3], ap1, ap2, tame[4];
    int nFmt = 0;
    Safety safety;
    int ctr = 0;
    double fcLP = 0, fcBP = 0, fcHP = 0;
    void updateFilters (double t);
};

// ----------------------------------------------------------------------------------------------------- Mode 2 combiner
struct PoolItem
{
    std::string name, cat;
    std::shared_ptr<const Audio> audio;     // mono, 44.1 kHz, C-tuned, no leading silence
    double period = 0;
    bool pitched = false;
    int rootMidi = 60;
    std::string id;                          // library file name
};
struct Layer
{
    std::string id, name, cat;              // pool item (by id, so locks survive a changed pool)
    bool primary = false, locked = false, reverse = false, manualGain = false;
    int octave = 0;                          // -12, 0, +12
    double stretch = 1;                      // 2 = half speed, 1, 0.5 = double speed
    float gain = 1, pan = 0;
};
std::string categorize (const std::string& name);
int categoryHue (const std::string& cat);
std::vector<Layer> composeLayers (int node, float intensity, const std::vector<PoolItem>& pool, uint32_t seed, const std::vector<std::string>& featured, bool hasBase, const std::vector<Layer>& prev);
struct MixInfo { int flipped = 0, nudged = 0, dup = 0; float suppressDb = 0, compDb = 0; };
Audio bakeLayers (const std::vector<Layer>& layers, const std::vector<PoolItem>& pool, const Audio* base, bool align, MixInfo* info = nullptr);
float defaultGain (const Layer& l);

// ---------------------------------------------------------------------------------------------------------- bake helpers
Audio bakeHybrid (const std::shared_ptr<const HybridSpec>& spec, double rate, double outSR, Safety* safetyOut, const std::vector<float>& refMono);
}   // namespace mutate
