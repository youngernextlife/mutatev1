#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <atomic>
#include "Core.h"

namespace mutate
{
struct SeedData
{
    Conformed c;
    Harmonics an;
    std::shared_ptr<DNA> dna;
    std::shared_ptr<Audio> src;      // mono, C-tuned, trimmed
    std::string name;
};

struct Node
{
    std::shared_ptr<const HybridSpec> spec;   // mode 1 only
    Safety safety;
    Audio audio;                              // stereo, 44.1 kHz - what the key plays in mode 2, preview in mode 1
    std::string tag;
    float t = 0;
    Genes genes {};
    std::vector<Layer> layers;                // mode 2
    std::vector<float> peaks;
    MixInfo mix;
};
struct LibItem { std::string name; std::shared_ptr<const Audio> audio; std::vector<float> peaks; };

struct Bank
{
    int mode = 0;
    Node center;
    std::array<Node, 8> nodes;
    std::vector<LibItem> lib;
    bool hasSeed = false;
    std::string seedName;
};
}

class MutateProcessor : public juce::AudioProcessor,
                        public juce::ChangeBroadcaster,
                        private juce::AudioProcessorValueTreeState::Listener,
                        private juce::Timer
{
public:
    MutateProcessor();
    ~MutateProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override { return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo(); }
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Mutate"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 3.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // ---- UI-facing API (message thread)
    std::shared_ptr<const mutate::Bank> getBank() const { const juce::SpinLock::ScopedLockType l (bankLock); return bank; }
    bool isBaking() const { return pending.load() > 0; }
    void loadSeedFile (const juce::File&);
    void mutateAgain();                         // new set of variations around the same centre
    void promote (int idx);                     // double-click
    void sendToOtherMode (int idx);             // triple-click: other mode + library
    juce::File saveToLibrary (int idx);
    juce::File writeNodeWav (int idx, const juce::File& dir, const juce::String& name);
    void exportKit (const juce::File& dir);
    void setCenterLayers (std::vector<mutate::Layer>);
    void rescanLibrary();
    juce::File libraryDir() const;
    juce::File inboxDir() const;                 // phone companion drops recordings here (WAV/AIFF/M4A/CAF/FLAC)
    void useLastRecordingAsSeed();               // newest phone recording becomes the Mode 1 seed
    juce::File lastRecording() const { return lastRec; }
    int recordingsReceived() const { return received.load(); }
    void auditionDown (int idx);
    void auditionUp();
    void selectNode (int idx) { selected = idx; }
    int getSelected() const { return selected.load(); }
    std::vector<mutate::Layer> centerLayers() const { const juce::SpinLock::ScopedLockType l (bankLock); return bank ? bank->center.layers : std::vector<mutate::Layer>(); }

    juce::AudioProcessorValueTreeState apvts;
    juce::MidiKeyboardState keyboardState;

private:
    struct BakeReq;
    void parameterChanged (const juce::String&, float) override { dirty = true; }
    void timerCallback() override;
    void requestBake (bool newRandom);
    void publish (std::shared_ptr<const mutate::Bank>, int gen);
    std::shared_ptr<const mutate::Bank> bakeBank (const BakeReq&);
    void setSeedFromAudio (const mutate::Audio&, const std::string& name, bool conform);
    static std::vector<float> peaksOf (const std::vector<float>&);
    std::vector<mutate::PoolItem> makePool (const std::vector<mutate::LibItem>&) const;

    mutable juce::SpinLock bankLock;
    std::shared_ptr<const mutate::Bank> bank;
    std::vector<std::shared_ptr<const mutate::Bank>> graveyard;   // message thread only; keeps banks alive while voices alias them
    std::shared_ptr<const mutate::SeedData> seed;
    std::shared_ptr<const mutate::Audio> baseAudio;                // mode 2 root layer
    std::vector<mutate::LibItem> lib;
    mutate::Genes baseGenes {};
    uint32_t rngSeed = 1;
    std::atomic<int> pending { 0 }, generation { 0 };
    std::atomic<bool> dirty { false };
    std::atomic<int> selected { -1 };
    std::atomic<int> auditionNode { -1 };
    juce::ThreadPool pool { 1 };
    int lastMode = 0;
    juce::File lastRec;
    std::atomic<int> received { 0 };
    int inboxTick = 0;
    bool scanned = false;
    void pollInbox();

    // ---- audio thread
    struct Voice
    {
        bool used = false, hybrid = false, rel = false;
        int note = -1; float vel = 1;
        mutate::HybridVoice hv;
        std::shared_ptr<const mutate::Audio> sample;
        double pos = 0, step = 1, relGain = 1;
        std::shared_ptr<const mutate::Bank> keep;
    };
    std::array<Voice, 16> voices;
    std::shared_ptr<const mutate::Bank> audioBank;
    std::vector<float> scratchL, scratchR;
    juce::Random rnd;
    int lastPickKind = -1, lastPickIdx = -1;
    double hostSR = 44100;
    uint32_t noteCounter = 0;
    void noteOn (int ch, int note, float vel);
    void noteOff (int note);
    void renderVoices (float* l, float* r, int n);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MutateProcessor)
};
