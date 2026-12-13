#include <set>
#include "../Source/PluginProcessor.h"
#include <cstdio>
#include "../Source/PluginEditor.h"
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { ++fails; std::printf("FAIL: "); } else std::printf("ok:   "); std::printf(__VA_ARGS__); std::printf("\n"); } while (0)

static void wait (MutateProcessor& p)
{
    for (int i = 0; i < 400; ++i) { juce::MessageManager::getInstance()->runDispatchLoopUntil (50); if (! p.isBaking() && p.getBank()) { juce::MessageManager::getInstance()->runDispatchLoopUntil (50); if (! p.isBaking()) return; } }
}
static float runNote (MutateProcessor& p, int note, int ch, int blocks, int& nonzeroBlocks, int release = -1)
{
    juce::AudioBuffer<float> buf (2, 512); float pk = 0; nonzeroBlocks = 0;
    for (int b = 0; b < blocks; ++b)
    {
        juce::MidiBuffer m;
        if (b == 0) m.addEvent (juce::MidiMessage::noteOn (ch, note, 0.9f), 0);
        if (b == release) m.addEvent (juce::MidiMessage::noteOff (ch, note), 0);
        p.processBlock (buf, m);
        float bp = buf.getMagnitude (0, 512); pk = std::max (pk, bp); if (bp > 1e-4f) ++nonzeroBlocks;
    }
    return pk;
}
int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    MutateProcessor p;
    p.setPlayConfigDetails (0, 2, 44100, 512);
    p.prepareToPlay (44100, 512);
    // synth test one-shot at ~E3 with leading silence
    juce::File wav = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("mutate_test_seed.wav");
    {
        wav.deleteFile(); juce::WavAudioFormat f; std::unique_ptr<juce::FileOutputStream> os (wav.createOutputStream());
        std::unique_ptr<juce::AudioFormatWriter> w (f.createWriterFor (os.get(), 44100, 1, 24, {}, 0)); os.release();
        juce::AudioBuffer<float> b (1, 44100);  b.clear();
        for (int i = 6000; i < 44100; ++i) { const double t = (i - 6000) / 44100.0; double v = 0; for (int k = 1; k <= 7; ++k) v += std::sin (2 * 3.14159265 * 164.8 * k * t) / k; b.setSample (0, i, (float) (0.4 * v * std::exp (-5 * t))); }
        w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
    }
    p.loadSeedFile (wav); wait (p);
    auto bank = p.getBank();
    CHECK (bank && bank->hasSeed && bank->mode == 0, "mode 1 bank baked with seed");
    int nz = 0;
    float pk = runNote (p, 60, 1, 60, nz);                       // key press plays centre
    CHECK (pk > 0.01f && pk <= 0.9f * 1.1f, "key C3 plays, peak %.3f, %d audible blocks", pk, nz);
    float worst = 0; for (int i = 0; i < 8; ++i) for (float v : bank->nodes[(size_t) i].audio.l) worst = std::max (worst, std::fabs (v));
    CHECK (worst <= 0.8901f, "8 variations baked, worst peak %.3f", worst);
    p.auditionDown (3); { juce::MidiBuffer m; juce::AudioBuffer<float> b (2, 512); p.processBlock (b, m); CHECK (b.getMagnitude (0, 512) > 0.001f, "audition click plays node 3"); } p.auditionUp();
    { juce::AudioBuffer<float> b (2, 512); for (int i = 0; i < 100; ++i) { juce::MidiBuffer m; p.processBlock (b, m); } }
    // hover / no key = silence
    { juce::AudioBuffer<float> b (2, 512); juce::MidiBuffer m; p.processBlock (b, m); CHECK (b.getMagnitude (0, 512) < 1e-6f, "silence with no input"); }
    // release gate
    { runNote (p, 60, 1, 1, nz); juce::AudioBuffer<float> b (2, 512); juce::MidiBuffer m; m.addEvent (juce::MidiMessage::noteOff (1, 60), 0); p.processBlock (b, m);
      juce::MidiBuffer m2; p.processBlock (b, m2); CHECK (b.getMagnitude (0, 512) < 1e-6f, "note-off gates the voice within one block after 10 ms"); }
    // mode 2
    p.apvts.getParameter ("mode")->setValueNotifyingHost (1.0f);
    // put two library items in
    p.saveToLibrary (0); p.saveToLibrary (2);
    wait (p); juce::MessageManager::getInstance()->runDispatchLoopUntil (600); wait (p);
    bank = p.getBank();
    CHECK (bank && bank->mode == 1 && bank->center.layers.size() >= 1, "mode 2 bank: %zu layers, lib %zu", bank ? bank->center.layers.size() : 0, bank ? bank->lib.size() : 0);
    p.selectNode (-1); pk = runNote (p, 60, 1, 80, nz); CHECK (pk > 0.01f, "mode 2 key plays, peak %.3f", pk);
    // random trigger
    p.apvts.getParameter ("random")->setValueNotifyingHost (1.0f);
    std::set<std::pair<int,int>> seen; int silent = 0;
    for (int i = 0; i < 40; ++i) { float q = runNote (p, 60 + (i % 5), 2, 12, nz); if (q < 0.001f) ++silent; }
    CHECK (silent == 0, "random trigger: 40 notes all sounded");
    {   // phone companion: drop a recording (with silence, off-pitch) into the Inbox
        auto inbox = p.inboxDir(); auto f = inbox.getChildFile ("phone_take.wav");
        { juce::WavAudioFormat w; std::unique_ptr<juce::FileOutputStream> os (f.createOutputStream()); std::unique_ptr<juce::AudioFormatWriter> wr (w.createWriterFor (os.get(), 48000, 1, 16, {}, 0)); os.release();
          juce::AudioBuffer<float> b (1, 48000); b.clear(); for (int i = 9000; i < 48000; ++i) { double t = (i - 9000) / 48000.0; b.setSample (0, i, (float) (0.5 * std::sin (2 * 3.14159265 * 175.0 * t) * std::exp (-4 * t))); }
          wr->writeFromAudioSampleBuffer (b, 0, 48000); }
        f.setLastModificationTime (juce::Time::getCurrentTime() - juce::RelativeTime::seconds (5));
        const int before = p.recordingsReceived();
        for (int i = 0; i < 40 && p.recordingsReceived() == before; ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
        CHECK (p.recordingsReceived() == before + 1 && p.lastRecording().existsAsFile() && ! f.existsAsFile(), "inbox: phone recording imported to library, original archived");
        wait (p); juce::MessageManager::getInstance()->runDispatchLoopUntil (300); wait (p);
        auto b2 = p.getBank(); bool inLib = false; for (auto& it : b2->lib) inLib |= juce::String (it.name).startsWith ("Mutate_Phone_");
        CHECK (inLib, "phone recording available as a Mode 2 layer source");
        p.useLastRecordingAsSeed(); wait (p); juce::MessageManager::getInstance()->runDispatchLoopUntil (300); wait (p);
        CHECK (p.getBank()->seedName.find ("Mutate_Phone_") == 0, "phone recording usable as Mode 1 seed (%s)", p.getBank()->seedName.c_str());
    }
    p.saveToLibrary (-1);
    {   // build the real editor and paint it to a PNG
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        ed->setBounds (0, 0, ed->getWidth(), ed->getHeight());
        juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
        auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.5f);
        juce::File out (juce::SystemStats::getEnvironmentVariable ("MUTATE_SHOT", "/tmp/mutate_ui.png"));
        out.deleteFile(); juce::FileOutputStream os (out); juce::PNGImageFormat png; png.writeImageToStream (img, os);
        CHECK (img.getWidth() > 100, "editor constructed and painted (%dx%d)", img.getWidth(), img.getHeight());
        ed.reset();
    }
    p.releaseResources();
    std::printf (fails ? "\n%d FAILED\n" : "\nALL PASSED\n", fails);
    return fails ? 1 : 0;
}
