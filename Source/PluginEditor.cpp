#include "PluginEditor.h"

// ---------------------------------------------------------------------------
// Version shown in the window, taken from the project VERSION in CMakeLists.txt,
// so it can never go out of date (e.g. "1.6.0" is shown as "v1.6").
#ifndef JucePlugin_VersionString
 #define JucePlugin_VersionString "0.0.0"
#endif
static juce::String sjamVersionText()
{
    auto v = juce::String (JucePlugin_VersionString);
    if (v.retainCharacters (".").length() == 2 && v.endsWith (".0"))
        v = v.dropLastCharacters (2);
    return "v" + v;
}


namespace
{
const juce::Colour bg (0xff15161a), panel (0xff1f2127), panelHi (0xff2a2d35), text (0xffe9e6df),
                   dim (0xff8d8a84), gold (0xffd9a441), rosin (0xffb5543a), teal (0xff4fa3a5);
}

// ================================================================ look & feel
SJAMStringsLook::SJAMStringsLook()
{
    setColour (juce::Slider::textBoxTextColourId, text);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Label::textColourId, text);
    setColour (juce::TextButton::textColourOffId, text);
    setColour (juce::TextButton::textColourOnId, bg);
}

void SJAMStringsLook::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&)
{
    const auto b = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (6.0f);
    const float r = juce::jmin (b.getWidth(), b.getHeight()) * 0.5f;
    const auto c = b.getCentre();
    const float ang = start + pos * (end - start);

    // track
    juce::Path track;
    track.addCentredArc (c.x, c.y, r - 3.0f, r - 3.0f, 0.0f, start, end, true);
    g.setColour (panelHi);
    g.strokePath (track, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    juce::Path val;
    val.addCentredArc (c.x, c.y, r - 3.0f, r - 3.0f, 0.0f, start, ang, true);
    g.setColour (gold);
    g.strokePath (val, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // body
    g.setColour (panel.brighter (0.08f));
    g.fillEllipse (c.x - r + 9.0f, c.y - r + 9.0f, (r - 9.0f) * 2.0f, (r - 9.0f) * 2.0f);
    juce::Path tick;
    tick.addRoundedRectangle (-1.5f, -(r - 11.0f), 3.0f, (r - 11.0f) * 0.55f, 1.5f);
    g.setColour (text);
    g.fillPath (tick, juce::AffineTransform::rotation (ang).translated (c.x, c.y));
}

void SJAMStringsLook::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down)
{
    auto r = b.getLocalBounds().toFloat().reduced (1.0f);
    const bool on = b.getToggleState();
    const auto accent = b.getProperties().getWithDefault ("accent", "gold").toString() == "teal" ? teal : gold;
    g.setColour (on ? accent : (over ? panelHi.brighter (0.1f) : panelHi));
    if (down) g.setColour (accent.darker (0.3f));
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (on ? accent.brighter (0.3f) : panelHi.brighter (0.25f));
    g.drawRoundedRectangle (r, 6.0f, 1.0f);
}

void SJAMStringsLook::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool over, bool)
{
    auto r = b.getLocalBounds().toFloat().reduced (1.0f);
    const bool on = b.getToggleState();
    g.setColour (on ? rosin : (over ? panelHi.brighter (0.1f) : panelHi));
    g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
    g.setColour (on ? bg : dim);
    g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
    g.drawText (b.getButtonText() + (on ? "  ON" : "  OFF"), r, juce::Justification::centred);
}

// ================================================================ editor
SJAMStringsEditor::SJAMStringsEditor (SJAMStringsProcessor& p) : AudioProcessorEditor (&p), proc (p)
{
    addAndMakeVisible (presets);
    setLookAndFeel (&look);

    addKnob (attack, "attack", "ATTACK", "How fast notes speak (default 10 ms)");
    addKnob (release, "release", "RELEASE", "How long notes ring after you let go");
    addKnob (bite, "bite", "BITE", "How much harder playing adds bow bite and brightness");
    addKnob (tone, "tone", "TONE", "Brightness of soft notes");
    addKnob (smooth, "smooth", "SMOOTH", "Anti-scratch: tames harsh 3-4 kHz bow noise");
    addKnob (vibrato, "vibrato", "VIBRATO", "Vibrato depth (modelled engine). Moving the mod wheel takes over: down = straight tone, up = intense");
    addKnob (width, "width", "WIDTH", "Stereo spread of the section");
    addKnob (hall, "reverb", "HALL", "Built-in hall reverb");
    addKnob (output, "output", "OUTPUT", "Output level");
    addKnob (curve, "velCurve", "VEL CURVE", "Left = easier to play loud, right = needs a harder touch");
    addKnob (players, "players", "PLAYERS", "1 = solo violin, 2-4 = a small section (modelled engine)");
    addKnob (aftertouch, "aftertouch", "AFTERTOUCH", "How much key pressure drives the bow: press in fast for bite, ease in for a swell");

    addAndMakeVisible (testMode);
    testModeAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, "testMode", testMode);
    testMode.onStateChange = [this] { if (testMode.getToggleState() != shownTestMode) updateTestModeVisibility(); };
    testMode.setTooltip ("Shows the A/B engine switch for comparing the two sounds");

    auto* engineParam = proc.apvts.getParameter ("engine");
    for (auto* b : { &engineA, &engineB, &engineAB })
    {
        addAndMakeVisible (*b);
        b->setClickingTogglesState (false);
    }
    engineB.getProperties().set ("accent", "teal");
    engineAB.getProperties().set ("accent", "rosin");
    auto pick = [engineParam] (int index)
    {
        engineParam->beginChangeGesture();
        engineParam->setValueNotifyingHost (engineParam->convertTo0to1 ((float) index));
        engineParam->endChangeGesture();
    };
    engineA.onClick = [pick] { pick (0); };
    engineB.onClick = [pick] { pick (1); };
    engineAB.onClick = [pick] { pick (2); };

    addAndMakeVisible (loadButton);
    loadButton.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Choose a folder of string sustain samples", proc.getSampleFolder());
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [this] (const juce::FileChooser& fc)
                              {
                                  const auto f = fc.getResult();
                                  if (f.isDirectory()) proc.loadSamples (f);
                              });
    };

    for (auto* l : { &sampleStatus, &hint })
    {
        addAndMakeVisible (*l);
        l->setJustificationType (juce::Justification::centredLeft);
    }
    sampleStatus.setFont (juce::Font (juce::FontOptions (13.0f)));
    hint.setFont (juce::Font (juce::FontOptions (12.0f)));
    hint.setColour (juce::Label::textColourId, dim);
    hint.setText ("Tip: in MainStage, map a button to 'Engine (A/B)' to switch while you play. Mod wheel = vibrato, aftertouch = bow.", juce::dontSendNotification);

    setSize (760, 470);
    updateTestModeVisibility();
    startTimerHz (30);
}

SJAMStringsEditor::~SJAMStringsEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void SJAMStringsEditor::addKnob (Knob& k, const juce::String& paramId, const juce::String& name, const juce::String& tip)
{
    k.slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    k.slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 70, 16);
    k.slider.setTooltip (tip);
    k.slider.setColour (juce::Slider::textBoxTextColourId, dim);
    addAndMakeVisible (k.slider);
    k.att = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, paramId, k.slider);
    k.label.setText (name, juce::dontSendNotification);
    k.label.setJustificationType (juce::Justification::centred);
    k.label.setFont (juce::Font (juce::FontOptions (12.0f, juce::Font::bold)));
    k.label.setColour (juce::Label::textColourId, text);
    addAndMakeVisible (k.label);
}

void SJAMStringsEditor::updateTestModeVisibility()
{
    const bool on = testMode.getToggleState();
    shownTestMode = on;
    for (juce::Component* c : { (juce::Component*) &engineA, (juce::Component*) &engineB, (juce::Component*) &engineAB, (juce::Component*) &hint })
        c->setVisible (on);
    resized();
    repaint();
}

void SJAMStringsEditor::timerCallback()
{
    const int engine = (int) std::lround (proc.apvts.getRawParameterValue ("engine")->load());
    engineA.setToggleState (engine == 0, juce::dontSendNotification);
    engineB.setToggleState (engine == 1, juce::dontSendNotification);
    engineAB.setToggleState (engine == 2, juce::dontSendNotification);

    juce::String status = proc.getSampleStatus();
    if (! proc.isLoadingSamples() && ! proc.samplesReady())
        status = "No samples found - engine B is silent. Run the installer again, or use 'Load samples...'";
    sampleStatus.setText (status, juce::dontSendNotification);
    sampleStatus.setColour (juce::Label::textColourId, proc.samplesReady() ? teal : (proc.isLoadingSamples() ? dim : rosin));

    const float v = std::max (proc.lastVelocity.load(), proc.lastPressure.load());
    shownVelocity = v > shownVelocity ? v : shownVelocity * 0.97f + v * 0.03f;
    repaint (velArea);
    repaint (blendArea);
}

void SJAMStringsEditor::paint (juce::Graphics& g)
{
    g.fillAll (bg);

    // header
    auto head = getLocalBounds().removeFromTop (56);
    g.setColour (panel);
    g.fillRect (head);
    g.setColour (gold);
    g.setFont (juce::FontOptions (24.0f, juce::Font::bold));
    g.drawText ("SJAM STRINGS", head.reduced (18, 0).removeFromLeft (260), juce::Justification::centredLeft);
    g.setColour (dim);
    g.setFont (juce::FontOptions (12.0f));
    g.drawText ("SJAM Audio  |  " + sjamVersionText(), head.reduced (18, 0).withTrimmedLeft (205).removeFromLeft (130),
                juce::Justification::centredLeft);

    // test panel
    if (! testArea.isEmpty())
    {
        g.setColour (panel);
        g.fillRoundedRectangle (testArea.toFloat(), 10.0f);
        g.setColour (rosin.withAlpha (0.6f));
        g.drawRoundedRectangle (testArea.toFloat().reduced (0.5f), 10.0f, 1.0f);
        g.setColour (dim);
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.drawText ("COMPARE ENGINES (level-matched)", testArea.reduced (14, 8).removeFromTop (14), juce::Justification::centredLeft);

        if (! blendArea.isEmpty())
        {
            const float blend = proc.engineBlend.load();
            g.setColour (panelHi);
            g.fillRoundedRectangle (blendArea.toFloat(), 3.0f);
            auto fill = blendArea.toFloat();
            const float x = fill.getX() + blend * (fill.getWidth() - 14.0f);
            g.setColour (blend > 0.5f ? teal : gold);
            g.fillRoundedRectangle (x, fill.getY(), 14.0f, fill.getHeight(), 3.0f);
        }
    }

    // velocity meter
    if (! velArea.isEmpty())
    {
        g.setColour (dim);
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.drawText ("VELOCITY", velArea.withHeight (14), juce::Justification::centredLeft);
        auto bar = velArea.withTrimmedTop (18).toFloat();
        g.setColour (panelHi);
        g.fillRoundedRectangle (bar, 4.0f);
        auto lit = bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, shownVelocity));
        g.setGradientFill (juce::ColourGradient (teal, bar.getX(), 0.0f, rosin, bar.getRight(), 0.0f, false));
        g.fillRoundedRectangle (lit, 4.0f);
        g.setColour (dim);
        g.setFont (juce::FontOptions (10.0f));
        g.drawText ("smooth", bar.reduced (6, 0), juce::Justification::centredLeft);
        g.drawText ("bite", bar.reduced (6, 0), juce::Justification::centredRight);
    }
}

void SJAMStringsEditor::resized()
{
    auto r = getLocalBounds();
    auto head = r.removeFromTop (56);
    testMode.setBounds (head.removeFromRight (150).reduced (14, 14));
    presets.setBounds (head.withTrimmedLeft (18 + 205 + 136).reduced (0, 14).withTrimmedRight (6));
    r.reduce (16, 12);

    if (testMode.getToggleState())
    {
        testArea = r.removeFromTop (118);
        auto t = testArea.reduced (14, 8);
        t.removeFromTop (18);
        auto buttons = t.removeFromTop (44);
        const int bw = (buttons.getWidth() - 24) / 3;
        engineA.setBounds (buttons.removeFromLeft (bw));
        buttons.removeFromLeft (12);
        engineB.setBounds (buttons.removeFromLeft (bw));
        buttons.removeFromLeft (12);
        engineAB.setBounds (buttons);
        t.removeFromTop (6);
        blendArea = t.removeFromTop (6);
        t.removeFromTop (6);
        hint.setBounds (t.removeFromTop (18));
        r.removeFromTop (10);
    }
    else
    {
        testArea = {};
        blendArea = {};
    }

    // sample status row
    auto status = r.removeFromTop (28);
    loadButton.setBounds (status.removeFromRight (130));
    sampleStatus.setBounds (status);
    r.removeFromTop (8);

    // knobs: two rows
    auto placeRow = [] (juce::Rectangle<int> row, std::initializer_list<Knob*> knobs)
    {
        const int w = row.getWidth() / (int) knobs.size();
        for (auto* k : knobs)
        {
            auto cell = row.removeFromLeft (w).reduced (4, 0);
            k->label.setBounds (cell.removeFromTop (16));
            k->slider.setBounds (cell);
        }
    };
    const int rowH = (r.getHeight() - 44) / 2;
    placeRow (r.removeFromTop (rowH), { &attack, &release, &bite, &tone, &smooth, &vibrato });
    auto row2 = r.removeFromTop (rowH);
    velArea = row2.removeFromRight (190).withSizeKeepingCentre (180, 40);
    placeRow (row2, { &aftertouch, &width, &hall, &curve, &players, &output });
}
