#include "PluginProcessor.h"
#include "PluginEditor.h"
using namespace mutate;

struct MutateProcessor::BakeReq
{
    int mode = 0;
    std::shared_ptr<const SeedData> seed;
    std::shared_ptr<const Audio> base;
    Genes baseGenes {};
    float depth = 0.5f, intensity = 0.5f;
    uint32_t rng = 1;
    std::vector<Layer> centerLayers;
    bool keepCenterLayers = false;
    std::vector<LibItem> lib;
    std::function<std::shared_ptr<const SeedData>()> makeSeed;
};

static juce::AudioProcessorValueTreeState::ParameterLayout makeLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "mode", 1 }, "Mode", StringArray { "1 - Resynth", "2 - Combine" }, 0));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "depth", 1 }, "Mutation depth", NormalisableRange<float> (0.1f, 1.0f, 0.001f), 0.5f));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "intensity", 1 }, "Effects intensity", NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.5f));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "random", 1 }, "Random trigger", false));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "rndsrc", 1 }, "Random source", StringArray { "Library + variations", "Library only", "Variations only" }, 0));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "autoseed", 1 }, "Phone recording becomes seed", false));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "gain", 1 }, "Output", NormalisableRange<float> (-24.0f, 6.0f, 0.1f), 0.0f));
    return l;
}

MutateProcessor::MutateProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "MUTATE", makeLayout())
{
    for (auto* id : { "mode", "depth", "intensity" }) apvts.addParameterListener (id, this);
    rngSeed = (uint32_t) juce::Time::currentTimeMillis();
    startTimer (250);          // nothing touches the disk in the constructor: the library is scanned from the first timer tick
}
MutateProcessor::~MutateProcessor()
{
    stopTimer();
    pool.removeAllJobs (true, 5000);
}

juce::File MutateProcessor::libraryDir() const
{
    auto d = juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Mutate").getChildFile ("Library");
    d.createDirectory();
    return d;
}

juce::File MutateProcessor::inboxDir() const
{
    auto d = juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Mutate").getChildFile ("Inbox");
    d.createDirectory();
    return d;
}

std::vector<float> MutateProcessor::peaksOf (const std::vector<float>& x)
{
    std::vector<float> p (64, 0.f);
    if (x.empty()) return p;
    for (size_t i = 0; i < x.size(); ++i) { auto& q = p[std::min<size_t> (63, i * 64 / x.size())]; q = std::max (q, std::fabs (x[i])); }
    return p;
}

// ------------------------------------------------------------------------------------------------ audio file helpers
static bool readAudioFile (const juce::File& f, Audio& out)
{
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (! r || r->lengthInSamples <= 0) return false;
    const int n = (int) std::min<juce::int64> (r->lengthInSamples, (juce::int64) (r->sampleRate * 12));
    juce::AudioBuffer<float> b ((int) std::max<unsigned> (1, r->numChannels), n);
    r->read (&b, 0, n, 0, true, true);
    out.sr = r->sampleRate; out.l.assign ((size_t) n, 0.f);
    for (int c = 0; c < b.getNumChannels(); ++c) for (int i = 0; i < n; ++i) out.l[(size_t) i] += b.getSample (c, i) / (float) b.getNumChannels();
    return true;
}
static bool writeWav (const juce::File& f, const Audio& a, int bits)
{
    f.deleteFile();
    std::unique_ptr<juce::FileOutputStream> os (f.createOutputStream());
    if (! os) return false;
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (os.get(), a.sr, a.stereo() ? 2u : 1u, bits, {}, 0));
    if (! w) return false;
    os.release();
    juce::AudioBuffer<float> b (a.stereo() ? 2 : 1, a.size());
    b.copyFrom (0, 0, a.l.data(), a.size());
    if (a.stereo()) b.copyFrom (1, 0, a.r.data(), a.size());
    return w->writeFromAudioSampleBuffer (b, 0, a.size());
}

void MutateProcessor::rescanLibrary()
{
    std::vector<LibItem> items;
    auto files = libraryDir().findChildFiles (juce::File::findFiles, false, "*.wav");
    files.sort();
    for (auto& f : files)
    {
        Audio a;
        if (! readAudioFile (f, a)) continue;
        const bool ours = f.getFileName().startsWith ("Mutate_");
        auto c = conformToC (a.l.data(), a.size(), a.sr, ours);
        if (c.data.size() < 64) continue;
        auto au = std::make_shared<Audio>(); au->l = std::move (c.data);
        items.push_back ({ f.getFileNameWithoutExtension().toStdString(), au, peaksOf (au->l) });
    }
    lib = std::move (items);
}

// ------------------------------------------------------------------------------------------------------ baking
std::vector<PoolItem> MutateProcessor::makePool (const std::vector<LibItem>& items) const
{
    std::vector<PoolItem> p;
    for (auto& it : items) { PoolItem pi; pi.name = it.name; pi.id = it.name; pi.cat = categorize (it.name); pi.audio = it.audio; pi.rootMidi = 60; p.push_back (pi); }
    return p;
}

static Node makeNode1 (const SeedData& sd, const Genes& g, float t, const std::string& tag)
{
    Node n; n.genes = g; n.t = t; n.tag = tag;
    n.spec = makeSpec (g, sd.dna, sd.an, sd.src);
    n.audio = bakeHybrid (n.spec, 1.0, kSR, &n.safety, sd.src->l);
    n.peaks.assign (64, 0.f);
    for (size_t i = 0; i < n.audio.l.size(); ++i) { auto& q = n.peaks[std::min<size_t> (63, i * 64 / n.audio.l.size())]; q = std::max (q, std::fabs (n.audio.l[i])); }
    return n;
}

std::shared_ptr<const Bank> MutateProcessor::bakeBank (const BakeReq& req)
{
    auto b = std::make_shared<Bank>();
    b->mode = req.mode; b->lib = req.lib;
    auto sd = req.seed;
    b->hasSeed = sd != nullptr;
    if (sd) b->seedName = sd->name;
    if (! sd) return b;
    auto fillPeaks = [] (Node& n)
    {
        n.peaks.assign (64, 0.f);
        for (size_t i = 0; i < n.audio.l.size(); ++i) { auto& q = n.peaks[std::min<size_t> (63, i * 64 / n.audio.l.size())]; q = std::max (q, std::fabs (n.audio.l[i])); }
    };
    if (req.mode == 0)
    {
        b->center = makeNode1 (*sd, req.baseGenes, 0.f, "centre");
        auto dirs = geneDirs (req.rng, 8);
        for (int i = 0; i < 8; ++i)
        {
            const double t = req.depth * kTMax * (0.55 + 0.45 * ((i * 5) % 8) / 7.0);
            auto off = offsetsFor (dirs[(size_t) i], t, i * 0.9);
            Genes g = req.baseGenes;
            for (int k = 0; k < kGenes; ++k) g[(size_t) k] = clampT (g[(size_t) k] + off[(size_t) k], -1.7f, 1.7f);
            b->nodes[(size_t) i] = makeNode1 (*sd, g, (float) t, geneTag (off));
        }
    }
    else
    {
        auto poolItems = makePool (req.lib);
        const Audio* base = req.base ? req.base.get() : sd->src.get();
        std::vector<Layer> prevLocked;
        for (auto& l : req.centerLayers) if (l.locked) prevLocked.push_back (l);
        auto layersC = (req.keepCenterLayers && ! req.centerLayers.empty()) ? req.centerLayers : composeLayers (0, req.intensity, poolItems, req.rng, {}, true, req.centerLayers);
        b->center.layers = layersC;
        b->center.audio = bakeLayers (layersC, poolItems, base, true, &b->center.mix);
        b->center.tag = "centre"; fillPeaks (b->center);
        for (int i = 0; i < 8; ++i)
        {
            auto& n = b->nodes[(size_t) i];
            n.layers = composeLayers (i + 1, req.intensity, poolItems, req.rng + (uint32_t) i * 31u, {}, true, prevLocked);
            n.audio = bakeLayers (n.layers, poolItems, base, true, &n.mix);
            n.t = 0.5f + 0.5f * ((i * 5) % 8) / 7.f; n.tag = std::to_string (n.layers.size()) + " layers";
            fillPeaks (n);
        }
    }
    return b;
}

void MutateProcessor::requestBake (bool newRandom)
{
    if (newRandom) rngSeed = rngSeed * 1664525u + 1013904223u;
    auto req = std::make_shared<BakeReq>();
    req->mode = (int) *apvts.getRawParameterValue ("mode");
    req->seed = seed; req->base = baseAudio; req->baseGenes = baseGenes;
    req->depth = *apvts.getRawParameterValue ("depth"); req->intensity = *apvts.getRawParameterValue ("intensity");
    req->rng = rngSeed; req->lib = lib;
    { const juce::SpinLock::ScopedLockType l (bankLock); if (bank && bank->mode == 1) req->centerLayers = bank->center.layers; }
    const int gen = ++generation; ++pending;
    pool.addJob ([this, req, gen] { auto b = bakeBank (*req); juce::MessageManager::callAsync ([this, b, gen] { publish (b, gen); }); });
}

void MutateProcessor::publish (std::shared_ptr<const Bank> b, int gen)
{
    --pending;
    if (gen == generation.load())
    {
        { const juce::SpinLock::ScopedLockType l (bankLock); if (bank) graveyard.push_back (bank); bank = b; }
        sendChangeMessage();
    }
}

void MutateProcessor::pollInbox()
{
    auto in = inboxDir();
    juce::Array<juce::File> files;
    for (auto* pat : { "*.wav", "*.aif", "*.aiff", "*.flac", "*.m4a", "*.caf", "*.mp3" }) files.addArray (in.findChildFiles (juce::File::findFiles, false, pat));
    for (auto& f : files)
    {
        // wait until the file stops growing (the phone may still be copying it)
        if (juce::Time::currentTimeMillis() - f.getLastModificationTime().toMilliseconds() < 1500) continue;
        Audio a;
        const bool ok = readAudioFile (f, a);
        auto done = in.getChildFile ("processed"); done.createDirectory();
        if (! ok) { f.moveFileTo (done.getNonexistentChildFile (f.getFileNameWithoutExtension() + "_unreadable", f.getFileExtension())); continue; }
        auto c = conformToC (a.l.data(), a.size(), a.sr, false);              // trim silence + tune to C, like every sample
        if (c.data.size() < 64) { f.moveFileTo (done.getNonexistentChildFile (f.getFileNameWithoutExtension() + "_empty", f.getFileExtension())); continue; }
        Audio out; out.l = std::move (c.data);
        auto dest = libraryDir().getNonexistentChildFile ("Mutate_Phone_" + f.getFileNameWithoutExtension(), ".wav");
        if (writeWav (dest, out, 24))
        {
            f.moveFileTo (done.getNonexistentChildFile (f.getFileNameWithoutExtension(), f.getFileExtension()));
            lastRec = dest; ++received;
            rescanLibrary();
            if ((int) *apvts.getRawParameterValue ("mode") == 1) requestBake (false);
            if (*apvts.getRawParameterValue ("autoseed") > 0.5f) loadSeedFile (dest);
            sendChangeMessage();
        }
    }
}

void MutateProcessor::useLastRecordingAsSeed() { if (lastRec.existsAsFile()) loadSeedFile (lastRec); }

void MutateProcessor::timerCallback()
{
    if (! scanned) { scanned = true; rescanLibrary(); sendChangeMessage(); }
    if (++inboxTick >= 8) { inboxTick = 0; pollInbox(); }
    graveyard.erase (std::remove_if (graveyard.begin(), graveyard.end(), [] (auto& p) { return p.use_count() == 1; }), graveyard.end());
    if (dirty.exchange (false)) requestBake (false);
}

// ------------------------------------------------------------------------------------------------ user actions
void MutateProcessor::loadSeedFile (const juce::File& f)
{
    Audio a;
    if (! readAudioFile (f, a)) return;
    auto name = f.getFileNameWithoutExtension().toStdString();
    auto req = std::make_shared<BakeReq>();
    req->mode = (int) *apvts.getRawParameterValue ("mode");
    req->depth = *apvts.getRawParameterValue ("depth"); req->intensity = *apvts.getRawParameterValue ("intensity");
    rngSeed = rngSeed * 1664525u + 1013904223u; req->rng = rngSeed; req->lib = lib;
    const int gen = ++generation; ++pending;
    auto audio = std::make_shared<Audio> (std::move (a));
    pool.addJob ([this, req, gen, audio, name]
    {
        auto sd = std::make_shared<SeedData>();
        sd->c = conformToC (audio->l.data(), audio->size(), audio->sr, false);
        sd->an = analyzeHarmonics (sd->c.data, sd->c.period, sd->c.pitched);
        sd->dna = std::make_shared<DNA> (extractDNA (sd->c.data, sd->an, sd->c.rootMidi));
        sd->src = std::make_shared<Audio>(); sd->src->l = sd->c.data; sd->name = name;
        req->seed = sd;
        auto b = bakeBank (*req);
        juce::MessageManager::callAsync ([this, b, gen, sd]
        {
            if (gen == generation.load()) { seed = sd; baseAudio = nullptr; baseGenes = {}; selected = -1; }
            publish (b, gen);
        });
    });
}

void MutateProcessor::mutateAgain() { requestBake (true); }

void MutateProcessor::promote (int idx)
{
    auto b = getBank();
    if (! b || ! b->hasSeed) return;
    if (idx < 0) return;
    if (b->mode == 0) baseGenes = b->nodes[(size_t) idx].genes;
    else
    {
        auto a = std::make_shared<Audio>(); a->l = b->nodes[(size_t) idx].audio.l;       // "bounce the layers"
        for (size_t i = 0; i < a->l.size(); ++i) a->l[i] = 0.5f * (b->nodes[(size_t) idx].audio.l[i] + b->nodes[(size_t) idx].audio.right()[i]);
        baseAudio = a;
    }
    selected = -1;
    requestBake (true);
}

juce::File MutateProcessor::writeNodeWav (int idx, const juce::File& dir, const juce::String& name)
{
    auto b = getBank();
    if (! b) return {};
    const Node& n = idx < 0 ? b->center : b->nodes[(size_t) idx];
    auto f = dir.getChildFile (name).withFileExtension ("wav");
    return writeWav (f, n.audio, 24) ? f : juce::File();
}

juce::File MutateProcessor::saveToLibrary (int idx)
{
    auto name = "Mutate_" + juce::Time::getCurrentTime().formatted ("%Y%m%d_%H%M%S") + "_" + juce::String (idx + 1);
    auto f = writeNodeWav (idx, libraryDir(), name);
    if (f.existsAsFile())
    {
        rescanLibrary();
        if ((int) *apvts.getRawParameterValue ("mode") == 1) requestBake (false);
        sendChangeMessage();
    }
    return f;
}

void MutateProcessor::sendToOtherMode (int idx)
{
    auto b = getBank();
    if (! b || ! b->hasSeed) return;
    const Node& n = idx < 0 ? b->center : b->nodes[(size_t) idx];
    saveToLibrary (idx);
    Audio a; a.sr = kSR; a.l.resize (n.audio.l.size());
    for (size_t i = 0; i < a.l.size(); ++i) a.l[i] = 0.5f * (n.audio.l[i] + n.audio.right()[i]);
    const int cur = (int) *apvts.getRawParameterValue ("mode");
    if (cur == 0)
    {   // resynth variation -> becomes the combine base, switch to mode 2
        baseAudio = std::make_shared<Audio> (std::move (a));
        if (auto* p = apvts.getParameter ("mode")) p->setValueNotifyingHost (1.0f);
    }
    else
    {   // combine bounce -> becomes the new resynth seed, switch to mode 1
        auto audio = std::make_shared<Audio> (std::move (a));
        auto req = std::make_shared<BakeReq>();
        req->mode = 0; req->depth = *apvts.getRawParameterValue ("depth"); req->intensity = *apvts.getRawParameterValue ("intensity");
        rngSeed = rngSeed * 1664525u + 1013904223u; req->rng = rngSeed; req->lib = lib;
        const int gen = ++generation; ++pending;
        if (auto* p = apvts.getParameter ("mode")) p->setValueNotifyingHost (0.0f);
        pool.addJob ([this, req, gen, audio]
        {
            auto sd = std::make_shared<SeedData>();
            sd->c = conformToC (audio->l.data(), audio->size(), audio->sr, true);
            sd->an = analyzeHarmonics (sd->c.data, sd->c.period, sd->c.pitched);
            sd->dna = std::make_shared<DNA> (extractDNA (sd->c.data, sd->an, sd->c.rootMidi));
            sd->src = std::make_shared<Audio>(); sd->src->l = sd->c.data; sd->name = "bounce";
            req->seed = sd;
            auto bk = bakeBank (*req);
            juce::MessageManager::callAsync ([this, bk, gen, sd] { if (gen == generation.load()) { seed = sd; baseGenes = {}; baseAudio = nullptr; selected = -1; } publish (bk, gen); });
        });
        return;
    }
    requestBake (true);
}

void MutateProcessor::exportKit (const juce::File& dir)
{
    dir.createDirectory();
    auto b = getBank();
    if (! b) return;
    const auto stamp = juce::Time::getCurrentTime().formatted ("%H%M%S");
    writeNodeWav (-1, dir, "Mutate_" + stamp + "_centre");
    for (int i = 0; i < 8; ++i) writeNodeWav (i, dir, "Mutate_" + stamp + "_var" + juce::String (i + 1));
    for (size_t i = 0; i < b->lib.size(); ++i) { Audio a; a.l = b->lib[i].audio->l; writeWav (dir.getChildFile ("lib_" + juce::String (b->lib[i].name)).withFileExtension ("wav"), a, 24); }
}

void MutateProcessor::setCenterLayers (std::vector<Layer> layers)
{
    auto req = std::make_shared<BakeReq>();
    req->mode = 1; req->seed = seed; req->base = baseAudio; req->lib = lib; req->rng = rngSeed;
    req->depth = *apvts.getRawParameterValue ("depth"); req->intensity = *apvts.getRawParameterValue ("intensity");
    req->centerLayers = std::move (layers); req->keepCenterLayers = true;
    const int gen = ++generation; ++pending;
    pool.addJob ([this, req, gen] { auto b = bakeBank (*req); juce::MessageManager::callAsync ([this, b, gen] { publish (b, gen); }); });
}

void MutateProcessor::auditionDown (int idx) { auditionNode = idx; keyboardState.noteOn (16, 60, 0.9f); }
void MutateProcessor::auditionUp() { keyboardState.noteOff (16, 60, 0.f); }

// ------------------------------------------------------------------------------------------------------ audio thread
void MutateProcessor::prepareToPlay (double sr, int block)
{
    hostSR = sr;
    scratchL.assign ((size_t) std::max (block, 4096), 0.f); scratchR = scratchL;
    for (auto& v : voices) { v.used = false; v.keep.reset(); }
    { const juce::SpinLock::ScopedLockType l (bankLock); audioBank = bank; }
}

void MutateProcessor::noteOn (int ch, int note, float vel)
{
    if (! audioBank || ! audioBank->hasSeed) return;
    const Bank& B = *audioBank;
    const double rate = std::pow (2.0, (note - 60) / 12.0);
    const bool aud = ch == 16;
    int kind = 0, idx = selected;                        // kind 0 = variation/centre node, 1 = library item
    if (aud) idx = auditionNode.load();
    else if (*apvts.getRawParameterValue ("random") > 0.5f)
    {
        const int src = (int) *apvts.getRawParameterValue ("rndsrc");
        const bool haveLib = ! B.lib.empty();
        const bool useLib = src == 1 ? haveLib : src == 2 ? false : (haveLib && rnd.nextBool());
        if (useLib)
        {
            kind = 1; idx = rnd.nextInt ((int) B.lib.size());
            if (B.lib.size() > 1) while (lastPickKind == 1 && idx == lastPickIdx) idx = rnd.nextInt ((int) B.lib.size());
        }
        else { idx = rnd.nextInt (8); while (lastPickKind == 0 && idx == lastPickIdx) idx = rnd.nextInt (8); }
        lastPickKind = kind; lastPickIdx = idx;
    }
    Voice* v = nullptr;
    for (auto& x : voices) if (x.used && x.note == note && ! aud) x.rel = true, x.hv.release();
    for (auto& x : voices) if (! x.used) { v = &x; break; }
    if (! v) { v = &voices[noteCounter % voices.size()]; v->hv.kill(); }
    v->used = true; v->note = aud ? -1 : note; v->rel = false; v->relGain = 1; v->vel = 0.3f + 0.7f * vel; v->keep = audioBank;
    if (aud) v->note = 1000 + 0;
    if (kind == 1)
    {
        v->hybrid = false; v->sample = std::shared_ptr<const Audio> (audioBank, B.lib[(size_t) idx].audio.get()); v->pos = 0;
        v->step = rate * kSR / hostSR;
    }
    else
    {
        const Node& n = idx < 0 ? B.center : B.nodes[(size_t) idx];
        if (B.mode == 0 && n.spec)
        {
            v->hybrid = true;
            v->hv.start (std::shared_ptr<const HybridSpec> (audioBank, n.spec.get()), rate, hostSR, true, noteCounter, true, n.safety);
        }
        else { v->hybrid = false; v->sample = std::shared_ptr<const Audio> (audioBank, &n.audio); v->pos = 0; v->step = rate * kSR / hostSR; }
    }
    ++noteCounter;
}

void MutateProcessor::noteOff (int note)
{
    for (auto& v : voices) if (v.used && ! v.rel && v.note == note) { v.rel = true; v.hv.release(); }
}

void MutateProcessor::renderVoices (float* l, float* r, int n)
{
    for (auto& v : voices)
    {
        if (! v.used) continue;
        if (v.hybrid)
        {
            std::fill (scratchL.begin(), scratchL.begin() + n, 0.f); std::fill (scratchR.begin(), scratchR.begin() + n, 0.f);
            const bool alive = v.hv.render (scratchL.data(), scratchR.data(), n);
            for (int i = 0; i < n; ++i) { l[i] += scratchL[(size_t) i] * v.vel; r[i] += scratchR[(size_t) i] * v.vel; }
            if (! alive) { v.used = false; v.keep.reset(); }
        }
        else
        {
            const auto& A = *v.sample; const float* al = A.l.data(); const float* ar = A.right().data(); const int N = A.size();
            const double relStep = 1.0 / (0.010 * hostSR);
            for (int i = 0; i < n; ++i)
            {
                const int p = (int) v.pos;
                if (p >= N - 1) { v.used = false; v.keep.reset(); break; }
                const float f = (float) (v.pos - p);
                float g = v.vel;
                if (v.rel) { v.relGain -= relStep; if (v.relGain <= 0) { v.used = false; v.keep.reset(); break; } g *= (float) v.relGain; }
                l[i] += (al[p] + (al[p + 1] - al[p]) * f) * g; r[i] += (ar[p] + (ar[p + 1] - ar[p]) * f) * g;
                v.pos += v.step;
            }
        }
    }
}

void MutateProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals nd;
    const int total = buffer.getNumSamples();
    buffer.clear();
    keyboardState.processNextMidiBuffer (midi, 0, total, true);
    { const juce::SpinLock::ScopedTryLockType l (bankLock); if (l.isLocked() && audioBank != bank) audioBank = bank; }
    float* L = buffer.getWritePointer (0); float* R = buffer.getNumChannels() > 1 ? buffer.getWritePointer (1) : L;
    int pos = 0;
    auto renderTo = [&] (int end)
    {
        while (pos < end) { const int n = std::min (end - pos, (int) scratchL.size()); renderVoices (L + pos, R + pos, n); pos += n; }
    };
    for (auto m : midi)
    {
        const auto msg = m.getMessage();
        renderTo (std::min (total, m.samplePosition));
        if (msg.isNoteOn()) noteOn (msg.getChannel(), msg.getNoteNumber(), msg.getFloatVelocity());
        else if (msg.isNoteOff()) { if (msg.getChannel() == 16) { for (auto& v : voices) if (v.used && v.note == 1000 && ! v.rel) { v.rel = true; v.hv.release(); } } else noteOff (msg.getNoteNumber()); }
        else if (msg.isAllNotesOff() || msg.isAllSoundOff()) for (auto& v : voices) if (v.used && ! v.rel) { v.rel = true; v.hv.release(); }
    }
    renderTo (total);
    const float g = juce::Decibels::decibelsToGain ((float) *apvts.getRawParameterValue ("gain"));
    buffer.applyGain (g);
    for (int c = 0; c < buffer.getNumChannels(); ++c)      // master soft limiter: stacked voices never clip the host
    {
        float* d = buffer.getWritePointer (c);
        for (int i = 0; i < total; ++i) d[i] = mutate::softKnee (std::isfinite (d[i]) ? d[i] : 0.f);
    }
}

// ------------------------------------------------------------------------------------------------------- state
void MutateProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto xml = apvts.copyState().createXml();
    if (! xml) return;
    xml->setAttribute ("rng", (int) rngSeed);
    juce::String g; for (float v : baseGenes) g << v << " ";
    xml->setAttribute ("genes", g);
    if (seed && seed->src)
    {
        juce::MemoryBlock mb;
        { juce::MemoryOutputStream os (mb, false); juce::WavAudioFormat wav; std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (&os, kSR, 1, 16, {}, 0));
          if (w) { juce::AudioBuffer<float> b (1, seed->src->size()); b.copyFrom (0, 0, seed->src->l.data(), seed->src->size()); w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples()); } }
        xml->setAttribute ("seedwav", mb.toBase64Encoding());
        xml->setAttribute ("seedname", juce::String (seed->name));
    }
    copyXmlToBinary (*xml, dest);
}

void MutateProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (! xml) return;
    apvts.replaceState (juce::ValueTree::fromXml (*xml));
    rngSeed = (uint32_t) xml->getIntAttribute ("rng", (int) rngSeed);
    auto gs = juce::StringArray::fromTokens (xml->getStringAttribute ("genes"), " ", "");
    for (int i = 0; i < kGenes && i < gs.size(); ++i) baseGenes[(size_t) i] = gs[i].getFloatValue();
    if (xml->hasAttribute ("seedwav"))
    {
        juce::MemoryBlock mb; mb.fromBase64Encoding (xml->getStringAttribute ("seedwav"));
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> r (wav.createReaderFor (new juce::MemoryInputStream (mb, false), true));
        if (r)
        {
            auto audio = std::make_shared<Audio>(); audio->l.resize ((size_t) r->lengthInSamples);
            juce::AudioBuffer<float> b (1, (int) r->lengthInSamples); r->read (&b, 0, (int) r->lengthInSamples, 0, true, false);
            std::copy (b.getReadPointer (0), b.getReadPointer (0) + audio->l.size(), audio->l.begin());
            auto name = xml->getStringAttribute ("seedname").toStdString();
            auto req = std::make_shared<BakeReq>();
            req->mode = (int) *apvts.getRawParameterValue ("mode"); req->baseGenes = baseGenes;
            req->depth = *apvts.getRawParameterValue ("depth"); req->intensity = *apvts.getRawParameterValue ("intensity"); req->rng = rngSeed; req->lib = lib;
            const int gen = ++generation; ++pending;
            pool.addJob ([this, req, gen, audio, name]
            {
                auto sd = std::make_shared<SeedData>();
                sd->c = conformToC (audio->l.data(), audio->size(), kSR, true);
                sd->an = analyzeHarmonics (sd->c.data, sd->c.period, sd->c.pitched);
                sd->dna = std::make_shared<DNA> (extractDNA (sd->c.data, sd->an, sd->c.rootMidi));
                sd->src = std::make_shared<Audio>(); sd->src->l = sd->c.data; sd->name = name;
                req->seed = sd;
                auto b = bakeBank (*req);
                juce::MessageManager::callAsync ([this, b, gen, sd] { if (gen == generation.load()) seed = sd; publish (b, gen); });
            });
        }
    }
}

juce::AudioProcessorEditor* MutateProcessor::createEditor() { return new MutateEditor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new MutateProcessor(); }
