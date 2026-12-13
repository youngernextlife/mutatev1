#pragma once
#include "PluginProcessor.h"

class MutateEditor : public juce::AudioProcessorEditor,
                     private juce::ChangeListener,
                     public juce::FileDragAndDropTarget
{
public:
    explicit MutateEditor (MutateProcessor&);
    ~MutateEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    bool isInterestedInFileDrag (const juce::StringArray& f) override { return f.size() > 0; }
    void filesDropped (const juce::StringArray& f, int, int) override { proc.loadSeedFile (juce::File (f[0])); }

private:
    class NodeComp;
    class LayerRow;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void rebuild();
    void layoutNodes();
    void select (int idx);

    juce::LookAndFeel_V4 laf { juce::LookAndFeel_V4::getLightColourScheme() };
    MutateProcessor& proc;
    std::shared_ptr<const mutate::Bank> bank;
    juce::OwnedArray<NodeComp> nodes;       // [0] centre, [1..8] variations
    juce::OwnedArray<LayerRow> rows;
    juce::TextButton loadBtn { "Load sample..." }, mutateBtn { "Mutate" }, exportBtn { "Export kit" }, libBtn { "Library folder" }, recBtn { "Use last phone recording" }, inboxBtn { "Inbox folder" };
    juce::ToggleButton autoBtn { "Auto-seed" };
    juce::ToggleButton randomBtn { "Random trigger" };
    juce::ComboBox modeBox, rndBox;
    juce::Slider depth, intensity, outGain;
    juce::Label depthL { {}, "Mutation depth" }, intL { {}, "Effects intensity" }, gainL { {}, "Output" }, status;
    juce::MidiKeyboardComponent keys;
    std::unique_ptr<juce::FileChooser> chooser;
    using SA = juce::AudioProcessorValueTreeState::SliderAttachment;
    using CA = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using BA = juce::AudioProcessorValueTreeState::ButtonAttachment;
    std::unique_ptr<SA> aDepth, aInt, aGain;
    std::unique_ptr<CA> aMode, aRnd;
    std::unique_ptr<BA> aRandom, aAuto;
    int selectedIdx = -1;
    juce::Rectangle<int> stage, layerArea;
    friend class NodeComp;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MutateEditor)
};
