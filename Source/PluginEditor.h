#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"
#include "SjamPresetBar.h"

class SJAMStringsLook : public juce::LookAndFeel_V4
{
public:
    SJAMStringsLook();
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool over, bool down) override;
};

class SJAMStringsEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit SJAMStringsEditor (SJAMStringsProcessor&);
    ~SJAMStringsEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void updateTestModeVisibility();

    struct Knob
    {
        juce::Slider slider;
        juce::Label label;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att;
    };
    void addKnob (Knob& k, const juce::String& paramId, const juce::String& name, const juce::String& tip);

    SJAMStringsProcessor& proc;
    sjam::PresetBar presets { proc, "SJAM Strings" };
    SJAMStringsLook look;
    juce::TooltipWindow tooltips { this, 600 };

    Knob attack, release, bite, tone, smooth, vibrato, width, hall, output, curve, players, aftertouch;

    juce::ToggleButton testMode { "TEST MODE" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> testModeAtt;

    juce::TextButton engineA { "A   MODELLED" }, engineB { "B   SAMPLED" }, engineAB { "A+B   LAYERED" };
    juce::TextButton loadButton { "Load samples..." };
    juce::Label sampleStatus, hint;
    std::unique_ptr<juce::FileChooser> chooser;

    float shownVelocity = 0.0f;
    bool shownTestMode = true;
    juce::Rectangle<int> testArea, velArea, blendArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SJAMStringsEditor)
};
