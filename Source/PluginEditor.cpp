#include "PluginEditor.h"
using namespace mutate;

static juce::Colour hueCol (float h, float s = 0.45f, float b = 0.92f) { return juce::Colour::fromHSV (h, s, b, 1.f); }

// -------------------------------------------------------------------------------------------------------------- node
class MutateEditor::NodeComp : public juce::Component
{
public:
    NodeComp (MutateEditor& e, int i) : ed (e), idx (i) { setRepaintsOnMouseActivity (true); }
    int idx;   // -1 centre, 0..7 variations
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (3);
        const Node* n = nodeData();
        const bool sel = ed.selectedIdx == idx, hot = down;
        const float hue = idx < 0 ? 0.58f : (idx * 0.125f + 0.05f);
        g.setColour (juce::Colours::black.withAlpha (0.07f)); g.fillEllipse (r.translated (0, 2));
        g.setColour (hot ? hueCol (hue, 0.35f, 1.f) : juce::Colours::white); g.fillEllipse (r);
        g.setColour (sel ? juce::Colour (0xff2563eb) : juce::Colour (0xffd0d4dc)); g.drawEllipse (r, sel ? 3.f : 1.5f);
        if (n && ! n->peaks.empty())
        {
            juce::Path p; auto c = r.reduced (r.getWidth() * 0.16f); const float mid = c.getCentreY();
            for (int i = 0; i < 64; ++i)
            {
                const float x = c.getX() + c.getWidth() * i / 63.f, h = std::min (1.f, n->peaks[(size_t) i]) * c.getHeight() * 0.42f;
                p.addRectangle (x - 0.9f, mid - h, 1.8f, std::max (1.f, 2 * h));
            }
            g.setColour (hueCol (hue, 0.75f, 0.85f)); g.fillPath (p);
        }
        g.setColour (juce::Colour (0xff6b7280)); g.setFont (11.f);
        if (n) g.drawText (juce::String (n->tag), getLocalBounds().removeFromBottom (14).translated (0, 2), juce::Justification::centred, true);
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        down = true; dragged = false; ed.select (idx);
        const int c = e.getNumberOfClicks();
        if (c == 1 || c == 2 || c >= 3) ed.proc.auditionDown (idx);    // click = select + audition
        if (c == 2) ed.proc.promote (idx);
        if (c >= 3) ed.proc.sendToOtherMode (idx);
        repaint();
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragged || e.getDistanceFromDragStart() < 10) return;
        dragged = true;
        auto f = ed.proc.writeNodeWav (idx, juce::File::getSpecialLocation (juce::File::tempDirectory), "Mutate_" + juce::String (idx < 0 ? "centre" : "var" + juce::String (idx + 1)));
        if (f.existsAsFile()) juce::DragAndDropContainer::performExternalDragDropOfFiles ({ f.getFullPathName() }, false, this);
    }
    void mouseUp (const juce::MouseEvent&) override { down = false; ed.proc.auditionUp(); repaint(); }
    const Node* nodeData() const { return ! ed.bank ? nullptr : (idx < 0 ? &ed.bank->center : &ed.bank->nodes[(size_t) idx]); }
private:
    MutateEditor& ed; bool down = false, dragged = false;
};

// ---------------------------------------------------------------------------------------------------------- layer row
class MutateEditor::LayerRow : public juce::Component
{
public:
    LayerRow (MutateEditor& e, int i, Layer l) : ed (e), idx (i), layer (std::move (l))
    {
        name.setText (juce::String (layer.name) + (layer.primary ? "  (root)" : ""), juce::dontSendNotification);
        name.setFont (juce::FontOptions (12.f)); name.setColour (juce::Label::textColourId, juce::Colour (0xff111827)); addAndMakeVisible (name);
        vol.setSliderStyle (juce::Slider::LinearHorizontal); vol.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0); vol.setRange (0.0, 1.5, 0.01); vol.setValue (layer.gain, juce::dontSendNotification);
        vol.onDragEnd = [this] { commit(); }; vol.onValueChange = [this] { if (! vol.isMouseButtonDown()) commit(); }; addAndMakeVisible (vol);
        rev.setButtonText ("rev"); rev.setToggleState (layer.reverse, juce::dontSendNotification); rev.onClick = [this] { commit(); }; addAndMakeVisible (rev);
        lock.setButtonText ("lock"); lock.setToggleState (layer.locked, juce::dontSendNotification); lock.onClick = [this] { commit(); }; addAndMakeVisible (lock);
        oct.addItemList ({ "-12", "0", "+12" }, 1); oct.setSelectedId (layer.octave < 0 ? 1 : layer.octave > 0 ? 3 : 2, juce::dontSendNotification); oct.onChange = [this] { commit(); }; addAndMakeVisible (oct);
        spd.addItemList ({ "0.5x", "1x", "2x" }, 1); spd.setSelectedId (layer.stretch > 1.5 ? 1 : layer.stretch < 0.75 ? 3 : 2, juce::dontSendNotification); spd.onChange = [this] { commit(); }; addAndMakeVisible (spd);
    }
    void resized() override
    {
        auto r = getLocalBounds();
        name.setBounds (r.removeFromLeft (150)); lock.setBounds (r.removeFromRight (56)); rev.setBounds (r.removeFromRight (52));
        spd.setBounds (r.removeFromRight (62).reduced (2)); oct.setBounds (r.removeFromRight (62).reduced (2)); vol.setBounds (r);
    }
private:
    void commit()
    {
        auto layers = ed.proc.centerLayers();
        if (idx >= (int) layers.size()) return;
        auto& l = layers[(size_t) idx];
        l.gain = (float) vol.getValue(); l.manualGain = true; l.reverse = rev.getToggleState(); l.locked = lock.getToggleState();
        l.octave = (oct.getSelectedId() - 2) * 12; l.stretch = spd.getSelectedId() == 1 ? 2.0 : spd.getSelectedId() == 3 ? 0.5 : 1.0;
        ed.proc.setCenterLayers (std::move (layers));
    }
    MutateEditor& ed; int idx; Layer layer;
    juce::Label name; juce::Slider vol; juce::ToggleButton rev, lock; juce::ComboBox oct, spd;
};

// ------------------------------------------------------------------------------------------------------------ editor
MutateEditor::MutateEditor (MutateProcessor& p)
    : AudioProcessorEditor (&p), proc (p), keys (p.keyboardState, juce::MidiKeyboardComponent::horizontalKeyboard)
{
    for (int i = 0; i < 9; ++i) { nodes.add (new NodeComp (*this, i - 1)); addAndMakeVisible (nodes.getLast()); }
    setLookAndFeel (&laf);
    for (auto* l : { &depthL, &intL, &gainL }) l->setColour (juce::Label::textColourId, juce::Colour (0xff111827));
    for (auto* c : std::initializer_list<juce::Component*> { &loadBtn, &mutateBtn, &exportBtn, &libBtn, &recBtn, &inboxBtn, &autoBtn, &randomBtn, &modeBox, &rndBox, &depth, &intensity, &outGain, &depthL, &intL, &gainL, &status, &keys }) addAndMakeVisible (c);
    modeBox.addItemList ({ "Mode 1 - Resynth", "Mode 2 - Combine" }, 1);
    rndBox.addItemList ({ "Library + variations", "Library only", "Variations only" }, 1);
    for (auto* s : { &depth, &intensity, &outGain }) { s->setSliderStyle (juce::Slider::LinearHorizontal); s->setTextBoxStyle (juce::Slider::TextBoxRight, false, 52, 20); }
    aDepth = std::make_unique<SA> (proc.apvts, "depth", depth); aInt = std::make_unique<SA> (proc.apvts, "intensity", intensity); aGain = std::make_unique<SA> (proc.apvts, "gain", outGain);
    aMode = std::make_unique<CA> (proc.apvts, "mode", modeBox); aRnd = std::make_unique<CA> (proc.apvts, "rndsrc", rndBox); aRandom = std::make_unique<BA> (proc.apvts, "random", randomBtn); aAuto = std::make_unique<BA> (proc.apvts, "autoseed", autoBtn);
    status.setColour (juce::Label::textColourId, juce::Colour (0xff6b7280)); status.setJustificationType (juce::Justification::centredLeft);
    keys.setKeyWidth (22.f); keys.setAvailableRange (24, 96); keys.setLowestVisibleKey (36);
    loadBtn.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Choose a one-shot", juce::File::getSpecialLocation (juce::File::userMusicDirectory), "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.m4a");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc) { if (fc.getResult().existsAsFile()) proc.loadSeedFile (fc.getResult()); });
    };
    mutateBtn.onClick = [this] { proc.mutateAgain(); };
    recBtn.onClick = [this] { proc.useLastRecordingAsSeed(); };
    inboxBtn.onClick = [this] { proc.inboxDir().revealToUser(); };
    libBtn.onClick = [this] { proc.libraryDir().revealToUser(); };
    exportBtn.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Export kit to folder...", juce::File::getSpecialLocation (juce::File::userMusicDirectory));
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& fc) { if (fc.getResult().isDirectory()) proc.exportKit (fc.getResult().getChildFile ("Mutate Kit")); });
    };
    proc.addChangeListener (this);
    setSize (900, 700);
    rebuild();
}
MutateEditor::~MutateEditor() { proc.removeChangeListener (this); setLookAndFeel (nullptr); }

void MutateEditor::select (int idx) { selectedIdx = idx; proc.selectNode (idx); repaint(); for (auto* n : nodes) n->repaint(); }
void MutateEditor::changeListenerCallback (juce::ChangeBroadcaster*) { rebuild(); }

void MutateEditor::rebuild()
{
    bank = proc.getBank();
    selectedIdx = proc.getSelected();
    rows.clear();
    if (bank && bank->hasSeed && bank->mode == 1)
    {
        auto layers = bank->center.layers;
        for (int i = 0; i < (int) layers.size(); ++i) { rows.add (new LayerRow (*this, i, layers[(size_t) i])); addAndMakeVisible (rows.getLast()); }
    }
    juce::String s;
    if (! bank || ! bank->hasSeed) s = "Drop a one-shot here or press Load sample. Click a node to audition - double-click to promote - triple-click to send to the other mode and save to the library.";
    else s = juce::String (bank->seedName) + "  -  " + juce::String ((int) bank->lib.size()) + " in library" + "  -  " + juce::String (proc.recordingsReceived()) + " phone recordings" + (proc.isBaking() ? "  -  baking..." : "");
    status.setText (s, juce::dontSendNotification);
    resized(); repaint();
    for (auto* n : nodes) n->repaint();
}

void MutateEditor::layoutNodes()
{
    if (nodes.size() < 9) return;
    const auto c = stage.getCentre().toFloat();
    const float R = std::min (stage.getWidth() * 0.5f, stage.getHeight() * 0.5f) - 52;
    nodes[0]->setBounds (juce::Rectangle<float> (150, 150).withCentre (c).toNearestInt());
    for (int i = 0; i < 8; ++i)
    {
        const float t = bank && bank->hasSeed ? juce::jlimit (0.f, 1.f, (bank->mode == 0 ? bank->nodes[(size_t) i].t / (float) kTMax : bank->nodes[(size_t) i].t)) : 0.7f;
        const float dist = R * (0.62f + 0.38f * t), a = juce::MathConstants<float>::twoPi * i / 8.f - juce::MathConstants<float>::halfPi;
        nodes[i + 1]->setBounds (juce::Rectangle<float> (92, 92).withCentre ({ c.x + std::cos (a) * dist * 1.25f, c.y + std::sin (a) * dist }).toNearestInt());
    }
}

void MutateEditor::resized()
{
    if (nodes.size() < 9) return;
    auto r = getLocalBounds().reduced (14);
    auto top = r.removeFromTop (30);
    top.removeFromLeft (110);
    loadBtn.setBounds (top.removeFromLeft (112)); top.removeFromLeft (6);
    modeBox.setBounds (top.removeFromLeft (150)); top.removeFromLeft (6);
    mutateBtn.setBounds (top.removeFromLeft (80)); top.removeFromLeft (6);
    exportBtn.setBounds (top.removeFromLeft (92)); top.removeFromLeft (6);
    libBtn.setBounds (top.removeFromLeft (110));
    r.removeFromTop (8);
    auto row2 = r.removeFromTop (28);
    depthL.setBounds (row2.removeFromLeft (100)); depth.setBounds (row2.removeFromLeft (190)); row2.removeFromLeft (10);
    intL.setBounds (row2.removeFromLeft (110)); intensity.setBounds (row2.removeFromLeft (190)); row2.removeFromLeft (10);
    gainL.setBounds (row2.removeFromLeft (50)); outGain.setBounds (row2);
    r.removeFromTop (4);
    auto row3 = r.removeFromTop (28);
    randomBtn.setBounds (row3.removeFromLeft (130)); rndBox.setBounds (row3.removeFromLeft (170)); row3.removeFromLeft (8);
    recBtn.setBounds (row3.removeFromLeft (170)); row3.removeFromLeft (4); inboxBtn.setBounds (row3.removeFromLeft (100)); row3.removeFromLeft (4); autoBtn.setBounds (row3.removeFromLeft (90));
    auto rowS = r.removeFromTop (20); status.setBounds (rowS);
    keys.setBounds (r.removeFromBottom (80));
    r.removeFromBottom (6);
    if (! rows.isEmpty())
    {
        layerArea = r.removeFromBottom (std::min (rows.size(), 4) * 28 + 6);
        auto la = layerArea.reduced (0, 3);
        for (auto* row : rows) row->setBounds (la.removeFromTop (28));
    }
    else layerArea = {};
    stage = r;
    layoutNodes();
}

void MutateEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::white);
    g.setColour (juce::Colour (0xff111827)); g.setFont (juce::FontOptions (20.f, juce::Font::bold));
    g.drawText ("Mutate", 14, 14, 100, 30, juce::Justification::centredLeft);
    if (! layerArea.isEmpty()) { g.setColour (juce::Colour (0xfff3f4f6)); g.fillRoundedRectangle (layerArea.toFloat(), 8.f); }
    // faint rings from the centre to each variation (distance = divergence)
    const auto c = stage.getCentre().toFloat();
    g.setColour (juce::Colour (0xffe5e7eb));
    for (int i = 1; i <= 8; ++i) g.drawLine (c.x, c.y, (float) nodes[i]->getBounds().getCentreX(), (float) nodes[i]->getBounds().getCentreY(), 1.f);
}
